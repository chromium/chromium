// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit;

import android.app.Activity;
import android.view.View;

import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.base.LocalizationUtils;

/**
 * Tracks desired (per-test) and applied (process-wide) RTL layout direction override state for
 * batched Chrome Activity test rules.
 */
@NullMarked
final class ChromeRtlState {
    private static final String TAG = "Transit";

    /** RTL override last applied via LocalizationUtils, or null for the system default. */
    private static @Nullable Boolean sApplied;

    private @Nullable Boolean mRequested;

    void setRequested(boolean rtlEnabled) {
        mRequested = rtlEnabled;
    }

    /**
     * Returns whether the Activity must be launched or relaunched before the test runs.
     *
     * <p>A live Activity is only checked against a direction requested already (e.g. from a
     * {@code @ClassParameter} constructor), since {@code @UseMethodParameterBefore} runs after
     * this.
     */
    boolean needsLaunchBeforeTest(@Nullable Activity activity) {
        return activity == null
                ? (mRequested != null || sApplied != null)
                : (mRequested != null && !matches());
    }

    /** Returns whether the running Activity needs to be relaunched to match layout direction. */
    boolean needsRelaunch(@Nullable Activity activity) {
        return (mRequested != null || sApplied != null) && (activity == null || !matches());
    }

    /**
     * Applies the requested RTL override (or clears it to follow the system default). Call while no
     * Chrome Activity is alive so the new one initializes with the requested layout direction.
     */
    void applyPreference() {
        Log.i(TAG, "Launching Activity with RTL layout direction %s", mRequested);
        Boolean requested = mRequested;
        ThreadUtils.runOnUiThreadBlocking(
                () -> LocalizationUtils.setPersistentRtlForTesting(requested));
        sApplied = requested;
    }

    /** Verifies the launched Activity observed the requested RTL override. */
    void verifyLaunched(@Nullable Activity activity) {
        boolean wantsRtl = wantsRtl();
        boolean actualRtl = ThreadUtils.runOnUiThreadBlocking(LocalizationUtils::isLayoutRtl);
        if (activity == null || actualRtl != wantsRtl) {
            throw new IllegalStateException(
                    (activity == null ? "null" : activity.getClass().getSimpleName())
                            + " was launched with RTL "
                            + (activity == null ? "unknown" : actualRtl)
                            + ", expected "
                            + wantsRtl);
        }
    }

    /** Finishes Activities configured by this test class, then clears the override. */
    static void resetAfterTestClass(Runnable finishActivities) {
        if (sApplied == null) return;
        try {
            finishActivities.run();
            sApplied = null;
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> LocalizationUtils.setPersistentRtlForTesting(null));
        }
    }

    static boolean isSystemLayoutRtl() {
        return ContextUtils.getApplicationContext()
                        .getResources()
                        .getConfiguration()
                        .getLayoutDirection()
                == View.LAYOUT_DIRECTION_RTL;
    }

    private boolean matches() {
        boolean wantsRtl = wantsRtl();
        boolean currentRtl = ThreadUtils.runOnUiThreadBlocking(LocalizationUtils::isLayoutRtl);
        boolean appliedRtl = sApplied != null ? sApplied : isSystemLayoutRtl();
        return currentRtl == wantsRtl && appliedRtl == wantsRtl;
    }

    private boolean wantsRtl() {
        return mRequested != null ? mRequested : isSystemLayoutRtl();
    }
}
