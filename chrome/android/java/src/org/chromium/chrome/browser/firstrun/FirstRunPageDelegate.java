// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.firstrun;

import androidx.annotation.StringRes;

import org.chromium.base.Promise;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninLoadPoint;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.ui.base.WindowAndroid;

/** Defines the host interface for First Run Experience pages. */
@NullMarked
public interface FirstRunPageDelegate {
    /**
     * Advances the First Run Experience to the next page. Successfully finishes FRE if the current
     * page is the last page.
     *
     * @return Whether advancing to the next page succeeded.
     */
    boolean advanceToNextPage();

    /**
     * Unsuccessfully aborts the First Run Experience. This usually means that the application will
     * be closed.
     */
    void abortFirstRunExperience();

    /**
     * Successfully completes the First Run Experience. All results will be packaged and sent over
     * to the main activity.
     */
    void completeFirstRunExperience();

    /**
     * Exit the First Run Experience without marking the flow complete. This will finish the first
     * run activity and start the main activity without setting any of the preferences tracking
     * whether first run has been completed.
     *
     * <p>Exposing this function is intended for use in scenarios where FRE is partially or
     * completely skipped. (e.g. in accordance with Enterprise polices)
     */
    void exitFirstRun();

    /** Returns whether chrome is launched as a custom tab. */
    boolean isLaunchedFromCct();

    /**
     * Notifies all interested parties that the user has accepted Chrome Terms of Service.
     * Must be called only after the delegate has fully initialized.
     * Does not automatically advance to the next page, call {@link #advanceToNextPage()} directly.
     * @param allowMetricsAndCrashUploading True if the user allows to upload crash dumps and
     *         collect stats.
     */
    void acceptTermsOfService(boolean allowMetricsAndCrashUploading);

    /**
     * Show an informational web page. The page doesn't show navigation control.
     *
     * @param url Resource id for the URL of the web page.
     */
    void showInfoPage(@StringRes int url);

    /**
     * Show an informational web page. The page doesn't show navigation control. This function does
     * not use LocalizationUtils.substituteLocalePlaceholder() and opens the URL as-is.
     *
     * @param url The URL of the web page. It must be a trusted, app-controlled URL starting with
     *     "https://".
     */
    void showInfoPage(String url);

    /**
     * Records the FRE progress histogram MobileFre.Progress.
     *
     * @param state FRE state to record.
     */
    void recordFreProgressHistogram(@MobileFreProgress int state);

    /** Records MobileFre.FromLaunch.NativeAndPoliciesLoaded histogram. */
    void recordLoadCompletedHistograms(@FullscreenSigninLoadPoint int slowestLoadPoint);

    /** Records MobileFre.FromLaunch.NativeInitialized histogram. */
    void recordNativeInitializedHistogram();

    /**
     * @return The supplier that provides the Profile (when available).
     */
    OneshotSupplier<ProfileProvider> getProfileProviderSupplier();

    /**
     * The supplier that supplies whether reading policy value is necessary. See {@link
     * PolicyLoadListener} for details.
     */
    OneshotSupplier<Boolean> getPolicyLoadListener();

    /** Returns the supplier that supplies child account status. */
    MonotonicObservableSupplier<Boolean> getChildAccountStatusSupplier();

    /**
     * Returns the promise that provides information about native initialization. Callers can use
     * {@link Promise#isFulfilled()} to check whether the native has already been initialized.
     */
    Promise<@Nullable Void> getNativeInitializationPromise();

    /** Return the {@link WindowAndroid} for the FirstRunActivity. */
    WindowAndroid getWindowAndroid();

    // TODO(crbug.com/494980777): Implement a generalized state restoration mechanism for
    // FirstRunFragments. Currently, FirstRunActivity suppresses fragment restoration via
    // #transformSavedInstanceStateForOnCreate, requiring fragments to manually coordinate state via
    // this delegate.

    /** Returns whether the Role Manager Dialog has been triggered. */
    boolean getPromoRoleManagerDialogTriggered();

    /** Sets whether the Role Manager Dialog has been triggered. */
    void setPromoRoleManagerDialogTriggered(boolean triggered);

    /** Returns whether the History Sync screen has been completed. */
    boolean getHistorySyncStepCompleted();

    /** Sets whether the History Sync screen has been completed. */
    void setHistorySyncStepCompleted(boolean completed);

    /** Returns the state shared between the Safety FRE promo pages. */
    SafetyPromoFirstRunState getSafetyPromoFirstRunState();

    /** Returns the {@link BottomSheetController} associated with the First Run Experience. */
    BottomSheetController getBottomSheetController();
}
