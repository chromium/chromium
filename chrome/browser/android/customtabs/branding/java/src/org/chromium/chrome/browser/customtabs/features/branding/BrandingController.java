// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.features.branding;

import android.app.Activity;
import android.os.SystemClock;
import android.view.LayoutInflater;

import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ApplicationStatus.ActivityStateListener;
import org.chromium.base.ApplicationStatus.WindowFocusChangedListener;
import org.chromium.base.CallbackController;
import org.chromium.base.Log;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.components.browser_ui.widget.text.TextViewWithCompoundDrawables;
import org.chromium.components.crash.PureJavaExceptionReporter;
import org.chromium.ui.widget.Toast;

import java.util.concurrent.TimeUnit;

/** Controls the strategy to start branding, and the duration to show branding. */
@NullMarked
public class BrandingController {
    private static final String TAG = "CctBrand";

    /**
     * The maximum time allowed from CCT Toolbar initialized until it should show the URL and title.
     */
    @VisibleForTesting static final int TOTAL_BRANDING_DELAY_MS = 1800;

    /**
     * The maximum time allowed to leave CCT Toolbar blank until showing branding or URL and title.
     */
    @VisibleForTesting static final int MAX_BLANK_TOOLBAR_TIMEOUT_MS = 500;

    /**
     * The minimum time required between two branding events to shown. If time elapsed since last
     * branding is less than this cadence, the branding check decision will be {@link
     * BrandingDecision.NONE}.
     */
    @VisibleForTesting static final int BRANDING_CADENCE_MS = (int) TimeUnit.HOURS.toMillis(1);

    private final CallbackController mCallbackController = new CallbackController();
    private final OneshotSupplierImpl<BrandingInfo> mBrandingInfo = new OneshotSupplierImpl<>();
    private final BrandingChecker mBrandingChecker;
    private final Activity mActivity;
    private final @Nullable String mAppId;
    private final String mBrowserName;
    private final int mToastTemplateId;
    private final @Nullable PureJavaExceptionReporter mExceptionReporter;
    // Non-null once initialized by onToolbarInitialized.
    private @MonotonicNonNull ToolbarBrandingDelegate mToolbarBrandingDelegate;
    private final ActivityStateListener mActivityStateListener = this::onActivityStateChange;
    private final WindowFocusChangedListener mWindowFocusChangedListener =
            this::onWindowFocusChanged;
    private @Nullable Toast mToast;
    private int mToastToken;
    private long mPendingToastDurationMs;
    private boolean mToastSuppressed;
    private long mToolbarInitializedTime;
    private boolean mIsDestroyed;

    private final MismatchNotificationCheckerFactory mMismatchNotificationCheckerFactory;
    private @Nullable MismatchNotificationChecker mMismatchNotificationChecker;

    /** Factory interface for mismatch notification checker. */
    public interface MismatchNotificationCheckerFactory {
        /**
         * Create a mismatch notification checker.
         *
         * @param appId The ID for the embedded app.
         * @return A mismatch notification checker, or null if the notification is suppressed or not
         *     applicable to the current session (e.g. Incognito profile, or ineligible app).
         */
        @Nullable MismatchNotificationChecker create(@Nullable String appId);
    }

    /**
     * Branding controller responsible for showing branding.
     *
     * @param activity Activity hosting the Custom Tab or Auth Tab.
     * @param appId The ID for the embedded app. Can be {@code null}
     * @param browserName The browser name shown on the branding toast.
     * @param toastTemplateId Resource ID of the string to be shown on Toast branding UI.
     * @param mismatchNotificationCheckerFactory A factory for mismatch notification checker.
     * @param exceptionReporter Optional reporter that reports wrong state quietly.
     */
    public BrandingController(
            Activity activity,
            @Nullable String appId,
            String browserName,
            @StringRes int toastTemplateId,
            MismatchNotificationCheckerFactory mismatchNotificationCheckerFactory,
            @Nullable PureJavaExceptionReporter exceptionReporter) {
        mActivity = activity;
        mAppId = appId;
        mBrowserName = browserName;
        mToastTemplateId = toastTemplateId;
        mMismatchNotificationCheckerFactory = mismatchNotificationCheckerFactory;
        mExceptionReporter = exceptionReporter;
        ApplicationStatus.registerStateListenerForActivity(mActivityStateListener, mActivity);
        ApplicationStatus.registerWindowFocusChangedListener(mWindowFocusChangedListener);
        mBrandingInfo.onAvailable(
                mCallbackController.makeCancelable((data) -> maybeMakeBrandingDecision()));

        // TODO(crbug.com/40234239): Start branding checker during CCT warm up.
        mBrandingChecker =
                new BrandingChecker(
                        appId,
                        SharedPreferencesBrandingTimeStorage.getInstance(),
                        mBrandingInfo::set,
                        BRANDING_CADENCE_MS,
                        BrandingDecision.TOAST);
        mBrandingChecker.executeWithTaskTraits(TaskTraits.USER_VISIBLE_MAY_BLOCK);
    }

    /**
     * Register the {@link ToolbarBrandingDelegate} from CCT Toolbar.
     *
     * @param delegate {@link ToolbarBrandingDelegate} instance from CCT Toolbar.
     */
    public void onToolbarInitialized(ToolbarBrandingDelegate delegate) {
        if (mIsDestroyed) {
            reportErrorMessage("BrandingController should not be access after destroyed.");
            return;
        }

        mToolbarInitializedTime = SystemClock.elapsedRealtime();
        mToolbarBrandingDelegate = delegate;

        // Start the task to timeout the branding check. If mBrandingChecker already finished,
        // canceling the task does nothing. Does not interrupt if the task is running, since the
        // BrandingChecker#doInBackground will collect metrics at the end.
        PostTask.postDelayedTask(
                TaskTraits.UI_USER_VISIBLE,
                mCallbackController.makeCancelable(
                        () -> mBrandingChecker.cancel(/* mayInterruptIfRunning= */ false)),
                MAX_BLANK_TOOLBAR_TIMEOUT_MS);

        // Set location bar to empty as controller is waiting for mBrandingDecision.
        // This should not cause any UI jank even if a decision is made immediately, as
        // state set in CustomTabToolbar#showEmptyLocationBar should be unset in any newer state.
        mToolbarBrandingDelegate.showEmptyLocationBar();

        maybeMakeBrandingDecision();
    }

    /** Make decision after BrandingChecker and mToolbarBrandingDelegate is ready. */
    private void maybeMakeBrandingDecision() {
        BrandingInfo info = mBrandingInfo.get();
        if (mToolbarBrandingDelegate == null || info == null) return;

        @BrandingDecision Integer brandingDecision = info.getDecision();

        // Mismatch notification checker is invoked when branding decision data is available
        // to respect the timing with which the decision is made. The decision making takes
        // place quite early without native layer involved, while the checker needs the native
        // layer to be initialized. For this reason, it is instantiated lazily only at this
        // point, where the native is likely to be ready for pre-warmed CCTs.
        if (mMismatchNotificationChecker == null) {
            mMismatchNotificationChecker = mMismatchNotificationCheckerFactory.create(mAppId);
        }
        if (mMismatchNotificationChecker != null) {
            var storage = SharedPreferencesBrandingTimeStorage.getInstance();
            assert mAppId != null;
            if (mMismatchNotificationChecker.maybeShow(
                    mAppId, info.lastShowTime, info.mimData, storage::putMimData)) {
                brandingDecision = BrandingDecision.MIM;
            }
        }

        long timeToolbarEmpty = SystemClock.elapsedRealtime() - mToolbarInitializedTime;
        long remainingBrandingTime = TOTAL_BRANDING_DELAY_MS - timeToolbarEmpty;

        assert brandingDecision != null : "Unreachable state!";

        switch (brandingDecision) {
            case BrandingDecision.MIM:
            case BrandingDecision.NONE:
                mToolbarBrandingDelegate.showRegularToolbar();
                break;
            case BrandingDecision.TOOLBAR:
                showToolbarBranding(remainingBrandingTime);
                break;
            case BrandingDecision.TOAST:
                mToolbarBrandingDelegate.showRegularToolbar();
                showToastBranding(remainingBrandingTime);
                break;
            default:
                assert false : "Unreachable state!";
        }
        info.setDecision(brandingDecision);
        finish();
    }

    private void showToolbarBranding(long durationMs) {
        if (mToolbarBrandingDelegate == null) return;
        mToolbarBrandingDelegate.showBrandingLocationBar();

        Runnable hideToolbarBranding = () -> mToolbarBrandingDelegate.showRegularToolbar();
        PostTask.postDelayedTask(
                TaskTraits.UI_DEFAULT,
                mCallbackController.makeCancelable(hideToolbarBranding),
                durationMs);
    }

    private boolean isActivityFinishingOrDestroyed() {
        return mActivity.isFinishing() || mActivity.isDestroyed();
    }

    private void showToastBranding(long durationMs) {
        if (mIsDestroyed) {
            reportErrorMessage("Toast should not get accessed after destroyed.");
            return;
        }
        if (mToastSuppressed || durationMs <= 0 || isActivityFinishingOrDestroyed()) {
            return;
        }
        @ActivityState int state = ApplicationStatus.getStateForActivity(mActivity);
        if (state == ActivityState.CREATED
                || state == ActivityState.STARTED
                || (state == ActivityState.RESUMED && !mActivity.hasWindowFocus())) {
            mPendingToastDurationMs = durationMs;
            return;
        }
        if (state != ActivityState.RESUMED) {
            return;
        }

        cancelToast();

        String toastText = mActivity.getString(mToastTemplateId, mBrowserName);
        TextViewWithCompoundDrawables runInChromeTextView =
                (TextViewWithCompoundDrawables)
                        LayoutInflater.from(mActivity)
                                .inflate(R.layout.custom_tabs_toast_branding_layout, null, false);
        runInChromeTextView.setText(toastText);

        Toast toast =
                new Toast(mActivity.getApplicationContext(), /* toastView= */ runInChromeTextView);
        toast.setDuration(Toast.LENGTH_LONG);
        mToast = toast;
        final int toastToken = ++mToastToken;
        toast.show();
        PostTask.postDelayedTask(
                TaskTraits.UI_DEFAULT,
                mCallbackController.makeCancelable(
                        () -> {
                            if (mToastToken == toastToken) {
                                cancelToast();
                            }
                        }),
                durationMs);
    }

    private void onActivityStateChange(Activity activity, @ActivityState int newState) {
        if (mIsDestroyed) return;
        if (newState == ActivityState.RESUMED) {
            maybeShowPendingToast();
        } else if (newState == ActivityState.PAUSED
                || newState == ActivityState.STOPPED
                || newState == ActivityState.DESTROYED) {
            mPendingToastDurationMs = 0;
            cancelToast();
            if (newState == ActivityState.DESTROYED) {
                ApplicationStatus.unregisterWindowFocusChangedListener(mWindowFocusChangedListener);
            }
        }
    }

    private void onWindowFocusChanged(Activity activity, boolean hasFocus) {
        if (mIsDestroyed || activity != mActivity) return;
        if (hasFocus) {
            maybeShowPendingToast();
        } else {
            mPendingToastDurationMs = 0;
            cancelToast();
        }
    }

    private void maybeShowPendingToast() {
        if (mPendingToastDurationMs <= 0) return;
        long durationMs = mPendingToastDurationMs;
        mPendingToastDurationMs = 0;
        showToastBranding(durationMs);
    }

    private void cancelToast() {
        ++mToastToken;
        if (mToast == null) return;
        Toast toast = mToast;
        mToast = null;
        toast.cancel();
    }

    /**
     * Cancels any active or pending branding toast and suppresses future toast display for this
     * controller (e.g., when a partial Custom Tab starts its close animation).
     */
    public void suppressToast() {
        mToastSuppressed = true;
        mPendingToastDurationMs = 0;
        cancelToast();
    }

    /** Prevent any updates to this instance and cancel all scheduled callbacks. */
    public void destroy() {
        mIsDestroyed = true;
        mPendingToastDurationMs = 0;
        mCallbackController.destroy();
        ApplicationStatus.unregisterActivityStateListener(mActivityStateListener);
        ApplicationStatus.unregisterWindowFocusChangedListener(mWindowFocusChangedListener);
        mBrandingChecker.cancel(true);
        cancelToast();
        if (mMismatchNotificationChecker != null) {
            mMismatchNotificationChecker.destroy();
            mMismatchNotificationChecker = null;
        }
    }

    private void reportErrorMessage(String message) {
        Log.e(TAG, message);
        if (mExceptionReporter != null) {
            mExceptionReporter.createAndUploadReport(new Throwable(message));
        }
    }

    private void finish() {
        var brandingDecision = getBrandingDecision();
        if (brandingDecision != null && brandingDecision == BrandingDecision.MIM) {
            var storage = SharedPreferencesBrandingTimeStorage.getInstance();
            storage.putLastShowTimeGlobal(SystemClock.elapsedRealtime());
        }
        // Post the task as it's not important to be complete during branding check.
        PostTask.postTask(
                TaskTraits.BEST_EFFORT,
                mCallbackController.makeCancelable(
                        () -> {
                            // Release the in-memory share pref from the current session if branding
                            // checker didn't timeout.
                            if (!mBrandingChecker.isCancelled()) {
                                SharedPreferencesBrandingTimeStorage.resetInstance();
                            }
                        }));
    }

    @VisibleForTesting
    @BrandingDecision
    @Nullable Integer getBrandingDecision() {
        BrandingInfo info = mBrandingInfo.get();
        return info != null ? info.getDecision() : null;
    }
}
