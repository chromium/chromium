// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.features;

import static android.view.WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_DEFAULT;

import static androidx.core.view.WindowInsetsCompat.Type.systemBars;
import static androidx.core.view.WindowInsetsControllerCompat.BEHAVIOR_SHOW_BARS_BY_SWIPE;
import static androidx.core.view.WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE;

import android.app.Activity;
import android.os.Build;
import android.os.Handler;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;

import androidx.core.view.WindowCompat;
import androidx.core.view.WindowInsetsControllerCompat;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.display_cutout.ActivityDisplayCutoutModeSupplier;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.DestroyObserver;
import org.chromium.chrome.browser.lifecycle.PauseResumeWithNativeObserver;
import org.chromium.chrome.browser.lifecycle.WindowFocusChangedObserver;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.edge_to_edge.EdgeToEdgeStateProvider;
import org.chromium.ui.edge_to_edge.EdgeToEdgeTokenHolder;
import org.chromium.ui.util.TokenHolder;

/** Allows to enter and exit immersive mode in TWAs and WebAPKs. */
@NullMarked
public class ImmersiveModeController
        implements WindowFocusChangedObserver, PauseResumeWithNativeObserver, DestroyObserver {
    private static final int ENTER_IMMERSIVE_MODE_ON_WINDOW_FOCUS_DELAY_MILLIS = 300;
    private static final int RESTORE_IMMERSIVE_MODE_DELAY_MILLIS = 3000;

    private final Activity mActivity;
    private final SettableNonNullObservableSupplier<Integer> mCutoutSupplier =
            ObservableSuppliers.createNonNull(LAYOUT_IN_DISPLAY_CUTOUT_MODE_DEFAULT);
    private final Handler mHandler = new Handler();
    private final Runnable mUpdateImmersiveFlagsRunnable = this::updateImmersiveFlags;
    private final EdgeToEdgeTokenHolder mEdgeToEdgeTokenHolder;
    private final @Nullable WebappInsetsConsumer mWebappInsetsConsumer;

    private boolean mInImmersiveMode;
    private boolean mIsImmersiveModeSticky;
    private int mWebappInsetsToken = TokenHolder.INVALID_TOKEN;

    private static final int IMMERSIVE_MODE_UI_FLAGS =
            View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                    | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                    | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION // hide nav bar
                    | View.SYSTEM_UI_FLAG_FULLSCREEN // hide status bar
                    | View.SYSTEM_UI_FLAG_LOW_PROFILE
                    | View.SYSTEM_UI_FLAG_IMMERSIVE;

    private static final int IMMERSIVE_STICKY_MODE_UI_FLAGS =
            (IMMERSIVE_MODE_UI_FLAGS & ~View.SYSTEM_UI_FLAG_IMMERSIVE)
                    | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY;

    public ImmersiveModeController(
            Activity activity,
            WindowAndroid windowAndroid,
            EdgeToEdgeStateProvider edgeToEdgeStateProvider,
            @Nullable WebappInsetsConsumer webappInsetsConsumer,
            ActivityLifecycleDispatcher lifecycleDispatcher) {
        mActivity = activity;
        mEdgeToEdgeTokenHolder = new EdgeToEdgeTokenHolder(edgeToEdgeStateProvider);
        mWebappInsetsConsumer = webappInsetsConsumer;
        lifecycleDispatcher.register(this);

        ActivityDisplayCutoutModeSupplier.attach(
                windowAndroid.getUnownedUserDataHost(), mCutoutSupplier);
    }

    /**
     * Sets activity's decor view into an immersive mode and ensures it stays that way.
     *
     * @param layoutInDisplayCutoutMode Integer defining how to deal with cutouts, see {@link
     *     android.view.WindowManager.LayoutParams#layoutInDisplayCutoutMode} and
     *     https://developer.android.com/guide/topics/display-cutout. {@link
     *     android.view.WindowManager.LayoutParams#LAYOUT_IN_DISPLAY_CUTOUT_MODE_DEFAULT} leaves any
     *     existing window cutout mode unchanged.
     * @param sticky Whether {@link View#SYSTEM_UI_FLAG_IMMERSIVE} or {@link
     *     View#SYSTEM_UI_FLAG_IMMERSIVE_STICKY} should be used. See
     *     https://developer.android.com/training/system-ui/immersive#sticky-immersive
     */
    public void enterImmersiveMode(int layoutInDisplayCutoutMode, boolean sticky) {
        if (mInImmersiveMode) return;

        mInImmersiveMode = true;
        mIsImmersiveModeSticky = sticky;

        Window window = mActivity.getWindow();
        View decor = window.getDecorView();

        // When we enter immersive mode for the first time, register a
        // SystemUiVisibilityChangeListener that restores immersive mode. This is necessary
        // because user actions like focusing a keyboard will break out of immersive mode.
        decor.setOnSystemUiVisibilityChangeListener(
                newFlags -> postSetImmersiveFlags(RESTORE_IMMERSIVE_MODE_DELAY_MILLIS));

        // In order to avoid a flicker during launch, set the display cutout mode now (vs
        // waiting for DisplayCutoutController to set the mode). Leave DEFAULT unset so a
        // tab-driven mode (e.g. SHORT_EDGES from viewport-fit=cover) is not clobbered on
        // re-entry.
        if (layoutInDisplayCutoutMode != LAYOUT_IN_DISPLAY_CUTOUT_MODE_DEFAULT) {
            setLayoutInDisplayCutoutMode(layoutInDisplayCutoutMode);
        }
        // Same reason: withhold the insets before the first inset pass, so the edge-to-edge
        // layout never pads the root view for a frame while the posted flags task is pending.
        updateEdgeToEdge(/* drawEdgeToEdge= */ true);

        postSetImmersiveFlags(0);
    }

    /** Exits immersive mode. */
    public void exitImmersiveMode() {
        if (!mInImmersiveMode) return;

        mInImmersiveMode = false;
        mHandler.removeCallbacks(mUpdateImmersiveFlagsRunnable);
        setLayoutInDisplayCutoutMode(LAYOUT_IN_DISPLAY_CUTOUT_MODE_DEFAULT);
        updateEdgeToEdge(/* drawEdgeToEdge= */ false);
        updateImmersiveFlags();
    }

    private void setLayoutInDisplayCutoutMode(int mode) {
        Window window = mActivity.getWindow();
        WindowManager.LayoutParams attributes = window.getAttributes();
        if (attributes.layoutInDisplayCutoutMode != mode) {
            attributes.layoutInDisplayCutoutMode = mode;
            window.setAttributes(attributes);
        }

        // Notify last: supplier observers (DisplayCutoutController, when the page uses
        // viewport-fit) synchronously write their own resolution of the cutout mode to this
        // window, which may differ from `mode`; notifying before the write above would let it
        // be overwritten.
        mCutoutSupplier.set(mode);
    }

    private void postSetImmersiveFlags(int delayInMills) {
        if (!mInImmersiveMode) return;

        mHandler.removeCallbacks(mUpdateImmersiveFlagsRunnable);
        mHandler.postDelayed(mUpdateImmersiveFlagsRunnable, delayInMills);
    }

    private void updateImmersiveFlags() {
        if (Build.VERSION.SDK_INT == Build.VERSION_CODES.R) {
            // For some reason, on Android R (11) setting the recommended immersive mode flags
            // (including BEHAVIOR_SHOW_BARS_BY_SWIPE) gives the behaviour of
            // BEHAVIOR_SHOW_BARS_BY_TOUCH. I can't reproduce this with a sample app, and I cannot
            // reproduce it with Chrome on an emulator. https://crbug.com/40780591
            updateImmersiveFlagsOnAndroid11();
        } else {
            updateImmersiveFlagsOnAndroidNot11();
        }
    }

    private void updateImmersiveFlagsOnAndroid11() {
        View decor = mActivity.getWindow().getDecorView();
        int currentFlags = decor.getSystemUiVisibility();

        int immersiveModeFlags =
                mIsImmersiveModeSticky ? IMMERSIVE_STICKY_MODE_UI_FLAGS : IMMERSIVE_MODE_UI_FLAGS;
        int desiredFlags =
                mInImmersiveMode
                        ? (currentFlags | immersiveModeFlags)
                        : (currentFlags & ~immersiveModeFlags);

        if (currentFlags != desiredFlags) {
            decor.setSystemUiVisibility(desiredFlags);
        }
    }

    // BEHAVIOR_SHOW_BARS_BY_SWIPE is deprecated.
    @SuppressWarnings("WrongConstant")
    private void updateImmersiveFlagsOnAndroidNot11() {
        Window window = mActivity.getWindow();
        View decor = window.getDecorView();

        WindowInsetsControllerCompat insetsController =
                WindowCompat.getInsetsController(window, decor);

        assert insetsController != null : "Decor View isn't attached to the Window.";

        if (mIsImmersiveModeSticky) {
            insetsController.setSystemBarsBehavior(BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        } else {
            insetsController.setSystemBarsBehavior(BEHAVIOR_SHOW_BARS_BY_SWIPE);
        }

        if (mInImmersiveMode) {
            insetsController.hide(systemBars());
        } else {
            insetsController.show(systemBars());
        }
    }

    private void updateEdgeToEdge(boolean drawEdgeToEdge) {
        if (drawEdgeToEdge) {
            mEdgeToEdgeTokenHolder.acquireTokenIfEmpty();
            if (mWebappInsetsConsumer != null && mWebappInsetsToken == TokenHolder.INVALID_TOKEN) {
                mWebappInsetsToken = mWebappInsetsConsumer.acquireEdgeToEdgeToken();
            }
        } else {
            mEdgeToEdgeTokenHolder.release();
            if (mWebappInsetsConsumer != null && mWebappInsetsToken != TokenHolder.INVALID_TOKEN) {
                mWebappInsetsConsumer.releaseEdgeToEdgeToken(mWebappInsetsToken);
                mWebappInsetsToken = TokenHolder.INVALID_TOKEN;
            }
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        if (hasFocus && mInImmersiveMode) {
            postSetImmersiveFlags(ENTER_IMMERSIVE_MODE_ON_WINDOW_FOCUS_DELAY_MILLIS);
        }
    }

    @Override
    public void onResumeWithNative() {
        if (mInImmersiveMode) {
            // Re-apply immersive mode when returning from background where the platform may
            // restore system bars.
            postSetImmersiveFlags(/* delayInMills= */ 0);
        }
    }

    @Override
    public void onPauseWithNative() {}

    @Override
    public void onDestroy() {
        mHandler.removeCallbacks(mUpdateImmersiveFlagsRunnable);
        updateEdgeToEdge(/* drawEdgeToEdge= */ false);
        ActivityDisplayCutoutModeSupplier.destroy(mCutoutSupplier);
    }
}
