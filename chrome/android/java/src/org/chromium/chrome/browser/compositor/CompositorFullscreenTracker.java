// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import static androidx.core.view.WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE;

import android.app.Activity;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;

import androidx.annotation.VisibleForTesting;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowCompat;
import androidx.core.view.WindowInsetsCompat;

import org.chromium.base.DeviceInfo;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.components.embedder_support.view.ContentView;

import java.util.function.Supplier;

/**
 * Tracks the fullscreen state of {@link CompositorViewHolder} and notifies {@link Listener} when it
 * changes.
 */
@NullMarked
final class CompositorFullscreenTracker {
    /** Listener notified when fullscreen state changes. */
    @FunctionalInterface
    interface Listener {
        /** Called when fullscreen state changes. */
        void onFullscreenChanged();
    }

    /**
     * Delay before notifying {@link Listener} in {@link #handleSystemUiVisibilityChange()} when
     * {@link #isLayoutFullscreen(int)} is true. Chosen by increasing the delay until the UI did not
     * reliably jump from updating too early.
     */
    private static final long SYSTEM_UI_VIEWPORT_UPDATE_DELAY_MS = 500;

    /** The {@link CompositorViewHolder} view whose fullscreen state is tracked. */
    private final View mHostView;

    /** Supplies the parent {@link Activity} of {@link CompositorViewHolder}. */
    private final Supplier<@Nullable Activity> mActivitySupplier;

    /** Same instance of the foreground tab holders array in {@link CompositorViewHolder}. */
    private final ForegroundTabHolder[] mForegroundTabHolders;

    /**
     * Runnable posted to {@link #mHostView} to invoke {@link Listener#onFullscreenChanged()}.
     * Stored as a single instance so {@link View#removeCallbacks(Runnable)} can cancel pending
     * callbacks by reference identity.
     */
    private final Runnable mNotifyFullscreenChangedRunnable;

    /** Whether {@link CompositorViewHolder} is currently fullscreen. */
    private boolean mIsFullscreen;

    CompositorFullscreenTracker(
            View hostView,
            Supplier<@Nullable Activity> activitySupplier,
            ForegroundTabHolder[] foregroundTabHolders,
            Listener listener) {
        mHostView = hostView;
        mActivitySupplier = activitySupplier;
        mForegroundTabHolders = foregroundTabHolders;
        mNotifyFullscreenChangedRunnable = listener::onFullscreenChanged;
    }

    /** Initializes fullscreen tracking for {@link CompositorViewHolder}. */
    void init() {
        mHostView.setOnSystemUiVisibilityChangeListener(
                visibility -> handleSystemUiVisibilityChange());

        if (isFullscreenApiMigrationEnabled()) {
            mHostView.setOnApplyWindowInsetsListener(
                    (view, windowInsets) -> {
                        handleSystemUiVisibilityChange();
                        return windowInsets;
                    });
        }

        handleSystemUiVisibilityChange();
    }

    /** Cleans up fullscreen tracking for {@link CompositorViewHolder}. */
    void destroy() {
        mHostView.removeCallbacks(mNotifyFullscreenChangedRunnable);
    }

    /** Returns whether {@link CompositorViewHolder} is currently fullscreen. */
    boolean isFullscreen() {
        return mIsFullscreen;
    }

    /**
     * Re-evaluates fullscreen state and schedules a {@link Listener} notification if it changed.
     */
    @VisibleForTesting
    void handleSystemUiVisibilityChange() {
        // TODO(crbug.com/590252660): Decide which ContentView to use when two tabs are shown.
        View view = mForegroundTabHolders[0].getContentView();
        if (view == null || !ViewCompat.isAttachedToWindow(view)) view = mHostView;

        int uiVisibility = 0;
        while (view != null) {
            uiVisibility |= view.getSystemUiVisibility();
            if (!(view.getParent() instanceof View)) break;
            view = (View) view.getParent();
        }

        boolean isFullscreen = isFullscreen(uiVisibility, view);
        boolean isLayoutFullscreen = isLayoutFullscreen(uiVisibility);

        if (mIsFullscreen == isFullscreen) return;
        mIsFullscreen = isFullscreen;

        mHostView.removeCallbacks(mNotifyFullscreenChangedRunnable);

        // When the window is laid out behind system bars, defer updating the viewport to allow
        // Android's animations to complete. View#getWindowVisibleDisplayFrame() values do not
        // update until a fair amount after onSystemUiVisibilityChange is broadcast.
        long delay = isLayoutFullscreen ? SYSTEM_UI_VIEWPORT_UPDATE_DELAY_MS : 0;
        mHostView.postDelayed(mNotifyFullscreenChangedRunnable, delay);
    }

    private static boolean isFullscreenApiMigrationEnabled() {
        return ChromeFeatures.FullscreenInsetsApiMigration.isEnabled() || DeviceInfo.isAutomotive();
    }

    /**
     * Returns whether the host view is currently fullscreen.
     *
     * @param uiVisibility Bitwise OR of {@link View#getSystemUiVisibility()} flags collected from
     *     the foreground tab's {@link ContentView} (or {@link #mHostView}) and its ancestor {@link
     *     View}s. Used when the legacy system UI flags API is active.
     * @param view The topmost ancestor {@link View} reached while walking up the view hierarchy,
     *     used to query root {@link WindowInsets} when {@link #isFullscreenApiMigrationEnabled()}
     *     is true.
     */
    private boolean isFullscreen(int uiVisibility, View view) {
        // If the fullscreen api migration is enabled, check the updated API instead.
        if (isFullscreenApiMigrationEnabled()) {
            WindowInsets rootWindowInsets = view.getRootWindowInsets();
            if (rootWindowInsets == null) return false;

            Activity activity = mActivitySupplier.get();
            Window window = activity != null ? activity.getWindow() : null;
            if (window == null) return false;

            View decorView = window.getDecorView();
            if (decorView == null) return false;

            return !WindowInsetsCompat.toWindowInsetsCompat(rootWindowInsets, view)
                            .isVisible(WindowInsetsCompat.Type.statusBars())
                    || WindowCompat.getInsetsController(window, decorView).getSystemBarsBehavior()
                            == BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE;
        }

        // SYSTEM_UI_FLAG_FULLSCREEN is cleared when showing the soft keyboard in older versions of
        // Android (prior to P). The immersive mode flags are not cleared, so use those in
        // combination to detect this state.
        return (uiVisibility & View.SYSTEM_UI_FLAG_FULLSCREEN) != 0
                || (uiVisibility & View.SYSTEM_UI_FLAG_IMMERSIVE) != 0
                || (uiVisibility & View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY) != 0;
    }

    /**
     * Returns whether the window is laid out behind the system bars (as if fullscreen), even while
     * system bars are visible or animating.
     *
     * @param uiVisibility Bitwise OR of {@link View#getSystemUiVisibility()} flags collected from
     *     the foreground tab's {@link ContentView} (or {@link #mHostView}) and its ancestor {@link
     *     View}s. Used when the legacy system UI flags API is active.
     */
    private boolean isLayoutFullscreen(int uiVisibility) {
        if (isFullscreenApiMigrationEnabled()) {
            Activity activity = mActivitySupplier.get();
            Window window = activity != null ? activity.getWindow() : null;
            View decorView = window != null ? window.getDecorView() : null;

            // TODO(crbug.com/41492646): Coordinate usage of #setDecorFitsSystemWindows
            return decorView != null && !decorView.getFitsSystemWindows();
        }

        return (uiVisibility & View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN) != 0;
    }
}
