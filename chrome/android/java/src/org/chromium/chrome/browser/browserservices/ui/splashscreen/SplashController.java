// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browserservices.ui.splashscreen;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.app.ActivityManager;
import android.graphics.PixelFormat;
import android.os.Build;
import android.os.SystemClock;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewPropertyAnimator;
import android.view.ViewTreeObserver;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.IntentUtils;
import org.chromium.base.ObserverList;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TraceEvent;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.RequiresNonNull;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.browserservices.trustedwebactivityui.TwaFinishHandler;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.customtabs.BaseCustomTabActivity;
import org.chromium.chrome.browser.customtabs.CustomTabOrientationController;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityTabProvider;
import org.chromium.chrome.browser.customtabs.content.TabCreationMode;
import org.chromium.chrome.browser.customtabs.content.TabObserverRegistrar;
import org.chromium.chrome.browser.customtabs.content.TabObserverRegistrar.CustomTabTabObserver;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.DestroyObserver;
import org.chromium.chrome.browser.lifecycle.InflationObserver;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.url.GURL;

import java.lang.reflect.Method;
import java.util.function.Supplier;

/** Shows and hides splash screen for Webapps, WebAPKs and TWAs. */
@NullMarked
public class SplashController extends CustomTabTabObserver
        implements InflationObserver, DestroyObserver, ApplicationStatus.ActivityStateListener {
    private static class SingleShotOnDrawListener implements ViewTreeObserver.OnDrawListener {
        private final View mView;
        private final Runnable mAction;
        private boolean mHasRun;

        public static void install(View view, Runnable action) {
            view.getViewTreeObserver()
                    .addOnDrawListener(new SingleShotOnDrawListener(view, action));
        }

        private SingleShotOnDrawListener(View view, Runnable action) {
            mView = view;
            mAction = action;
        }

        @Override
        public void onDraw() {
            if (mHasRun) return;
            mHasRun = true;
            mAction.run();
            // Cannot call removeOnDrawListener within OnDraw, so do on next tick.
            mView.post(() -> mView.getViewTreeObserver().removeOnDrawListener(this));
        }
    }

    private final Activity mActivity;
    private final ActivityLifecycleDispatcher mLifecycleDispatcher;
    private final TabObserverRegistrar mTabObserverRegistrar;
    private final TwaFinishHandler mFinishHandler;
    private final CustomTabActivityTabProvider mTabProvider;
    private final Supplier<@Nullable CompositorViewHolder> mCompositorViewHolder;

    private @Nullable SplashDelegate mDelegate;

    /** View to which the splash screen is added. */
    private @MonotonicNonNull ViewGroup mParentView;

    private @Nullable View mSplashView;

    private @Nullable ViewPropertyAnimator mFadeOutAnimator;

    /** The duration of the splash hide animation. */
    private long mSplashHideAnimationDurationMs;

    /** Whether the splash hide animation was started. */
    private boolean mWasSplashHideAnimationStarted;

    /** Time that the splash screen was shown. */
    private long mSplashShownTimestamp;

    /** Indicates whether translucency should be removed. */
    private final boolean mIsWindowInitiallyTranslucent;

    /** Whether translucency was removed. */
    private boolean mRemovedTranslucency;

    private final ObserverList<SplashscreenObserver> mObservers;

    public SplashController(
            Activity activity,
            ActivityLifecycleDispatcher lifecycleDispatcher,
            TabObserverRegistrar tabObserverRegistrar,
            TwaFinishHandler finishHandler,
            CustomTabActivityTabProvider tabProvider,
            Supplier<@Nullable CompositorViewHolder> compositorViewHolder,
            CustomTabOrientationController customTabOrientationController) {
        mActivity = activity;
        mLifecycleDispatcher = lifecycleDispatcher;
        mTabObserverRegistrar = tabObserverRegistrar;
        mObservers = new ObserverList<>();
        mFinishHandler = finishHandler;
        mTabProvider = tabProvider;
        mCompositorViewHolder = compositorViewHolder;

        mIsWindowInitiallyTranslucent =
                BaseCustomTabActivity.isWindowInitiallyTranslucent(activity);

        mLifecycleDispatcher.register(this);
        mTabObserverRegistrar.registerActivityTabObserver(this);
    }

    public void setConfigAndShowSplash(
            SplashDelegate delegate, long splashHideAnimationDurationMs) {
        mDelegate = delegate;
        mSplashHideAnimationDurationMs = splashHideAnimationDurationMs;
        mSplashShownTimestamp = SystemClock.elapsedRealtime();
        try (TraceEvent te = TraceEvent.scoped("SplashScreen.build")) {
            mSplashView = mDelegate.buildSplashView();
        }
        if (mSplashView == null) {
            mTabObserverRegistrar.unregisterActivityTabObserver(this);
            mLifecycleDispatcher.unregister(this);
            if (mIsWindowInitiallyTranslucent) {
                removeTranslucency();
            }
            return;
        }

        mParentView = mActivity.findViewById(android.R.id.content);
        mParentView.addView(mSplashView);
        ApplicationStatus.registerStateListenerForActivity(this, mActivity);

        recordTraceEventsShowedSplash();

        // If the client's activity is opaque, finishing the activities one after another may lead
        // to bottom activity showing itself in a short flash. The problem can be solved by bottom
        // activity killing the whole task.
        mFinishHandler.setShouldAttemptFinishingTask(true);
    }

    /**
     * Brings splash view back to the front of the parent's view hierarchy, reattaching the view to
     * the parent if necessary.
     */
    public void bringSplashBackToFront() {
        if (mSplashView == null) return;

        assumeNonNull(mParentView);

        if (mSplashView.getParent() != null) {
            mParentView.removeView(mSplashView);
        }
        mParentView.addView(mSplashView);
    }

    public @Nullable View getSplashScreenForTests() {
        return mSplashView;
    }

    public boolean wasSplashScreenHiddenForTests() {
        return mSplashShownTimestamp > 0 && mSplashView == null;
    }

    @Override
    public void onPreInflationStartup() {}

    @Override
    public void onPostInflationStartup() {
        bringSplashBackToFront();
    }

    @Override
    public void onActivityStateChange(Activity activity, @ActivityState int newState) {
        if (newState != ActivityState.STOPPED) return;
        if (mSplashView == null || !canHideSplashScreen()) return;

        maybeRemoveTranslucency();

        if (mFadeOutAnimator != null) {
            mFadeOutAnimator.cancel();
            mFadeOutAnimator = null;
        }

        mWasSplashHideAnimationStarted = true;
        mTabObserverRegistrar.unregisterActivityTabObserver(this);

        View coordinator = mActivity.findViewById(R.id.coordinator);
        if (coordinator != null) {
            coordinator.setVisibility(View.VISIBLE);
        }

        // Clear observers without firing notifySplashscreenHidden() because per-activity
        // ActivityStateListeners run before ApplicationStatus's application-state listeners
        // that mark the session as backgrounded for UMA.
        mObservers.clear();
        hideSplashNow(mTabProvider.getTab());
    }

    @Override
    public void onDestroy() {
        ApplicationStatus.unregisterActivityStateListener(this);
        mTabObserverRegistrar.unregisterActivityTabObserver(this);
        mWasSplashHideAnimationStarted = true;
        if (mFadeOutAnimator != null) {
            mFadeOutAnimator.cancel();
            mFadeOutAnimator = null;
        }
        if (mSplashView != null) {
            if (mParentView != null) {
                mParentView.removeView(mSplashView);
            }
            mSplashView = null;
        }
        mDelegate = null;
        mObservers.clear();
    }

    @Override
    public void didFirstVisuallyNonEmptyPaint(Tab tab) {
        if (canHideSplashScreen()) {
            hideSplash(tab, /* loadFailed= */ false);
        }
    }

    @Override
    public void onPageLoadFinished(Tab tab, GURL url) {
        if (canHideSplashScreen()) {
            hideSplash(tab, /* loadFailed= */ false);
        }
    }

    @Override
    public void onPageLoadFailed(Tab tab, int errorCode) {
        if (canHideSplashScreen()) {
            hideSplash(tab, /* loadFailed= */ true);
        }
    }

    @Override
    public void onInteractabilityChanged(Tab tab, boolean isInteractable) {
        boolean isRestoredOrReparentedWithoutLoad =
                mTabProvider.getInitialTabCreationMode() == TabCreationMode.RESTORED
                        || IntentUtils.safeGetBooleanExtra(
                                mActivity.getIntent(),
                                IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING,
                                false);
        if (!tab.isLoading()
                && isInteractable
                && isRestoredOrReparentedWithoutLoad
                && canHideSplashScreen()) {
            hideSplash(tab, /* loadFailed= */ false);
        }
    }

    @Override
    public void onCrash(Tab tab) {
        hideSplash(tab, /* loadFailed= */ true);
    }

    private boolean canHideSplashScreen() {
        assumeNonNull(mDelegate);
        return !mDelegate.shouldWaitForSubsequentPageLoadToHideSplash();
    }

    /** Hides the splash screen. */
    private void hideSplash(final Tab tab, boolean loadFailed) {
        if (mLifecycleDispatcher.isActivityFinishingOrDestroyed()) {
            return;
        }

        maybeRemoveTranslucency();

        if (loadFailed) {
            animateHideSplash(tab);
            return;
        }
        // Delay hiding the splash screen till the compositor has finished drawing the next frame.
        // Without this callback we were seeing a short flash of white between the splash screen and
        // the web content (crbug.com/40526382).
        assumeNonNull(mCompositorViewHolder.get())
                .getCompositorView()
                .surfaceRedrawNeededAsync(
                        () -> ThreadUtils.runOnUiThread(() -> animateHideSplash(tab)));
    }

    private void maybeRemoveTranslucency() {
        if (!mIsWindowInitiallyTranslucent || mRemovedTranslucency) return;

        removeTranslucency();

        // Activity#convertFromTranslucent() incorrectly makes the Window opaque -
        // WindowStateAnimator#setOpaqueLocked(true) - when a surface view is
        // attached. This is fixed in http://b/126897750#comment14. The
        // Window currently has format PixelFormat.TRANSLUCENT (Set by the SurfaceView's
        // ViewParent#requestTransparentRegion() call). Swap the pixel format to
        // force an opacity change back to non-opaque.
        mActivity.getWindow().setFormat(PixelFormat.TRANSPARENT);

        assumeNonNull(mParentView);
        mParentView.invalidate();
    }

    private void removeTranslucency() {
        // Removing translucency is important for performance, otherwise the windows under Chrome
        // will continue being drawn (e.g. launcher with wallpaper). Without removing translucency,
        // we also see visual glitches in the following cases:
        // - closing activity (example: https://crbug.com/40582399#comment42)
        // - send activity to the background (example: https://crbug.com/40582399#comment31)

        mRemovedTranslucency = true;

        // Removing the temporary translucency, so that underlying windows don't get drawn.
        try {
            Method method = Activity.class.getDeclaredMethod("convertFromTranslucent");
            method.setAccessible(true);
            method.invoke(mActivity);
        } catch (ReflectiveOperationException e) {
        }

        // When in desktop windowing mode (where Activities have a border and caption bar), we've
        // got to update the task description for convertFromTranslucent to take effect. This was
        // fixed in Android 16, see https://crbug.com/390368429.
        if (Build.VERSION.SDK_INT <= Build.VERSION_CODES.VANILLA_ICE_CREAM) {
            mActivity.setTaskDescription(new ActivityManager.TaskDescription());
        }

        notifyTranslucencyRemoved();
    }

    private void animateHideSplash(final Tab tab) {
        if (mWasSplashHideAnimationStarted) return;

        mWasSplashHideAnimationStarted = true;
        mTabObserverRegistrar.unregisterActivityTabObserver(this);

        recordTraceEventsStartedHidingSplash();

        // Show browser UI in case we hid it in onPostInflationStartup().
        mActivity.findViewById(R.id.coordinator).setVisibility(View.VISIBLE);

        if (mSplashHideAnimationDurationMs == 0) {
            hideSplashNow(tab);
            return;
        }

        assumeNonNull(mSplashView);
        mFadeOutAnimator =
                mSplashView
                        .animate()
                        .alpha(0f)
                        .setDuration(mSplashHideAnimationDurationMs)
                        .withEndAction(() -> hideSplashNow(tab));
    }

    private void hideSplashNow(@Nullable Tab tab) {
        assumeNonNull(mParentView);
        assumeNonNull(mSplashView);
        assumeNonNull(mDelegate);
        mParentView.removeView(mSplashView);

        long splashHiddenTimestamp = SystemClock.elapsedRealtime();
        recordTraceEventsFinishedHidingSplash();

        assert mSplashShownTimestamp != 0;
        mDelegate.onSplashHidden(tab, mSplashShownTimestamp, splashHiddenTimestamp);
        notifySplashscreenHidden(mSplashShownTimestamp, splashHiddenTimestamp);

        mFinishHandler.setShouldAttemptFinishingTask(false);

        mLifecycleDispatcher.unregister(this);
        ApplicationStatus.unregisterActivityStateListener(this);

        mDelegate = null;
        mSplashView = null;
        mFadeOutAnimator = null;
    }

    /** Register an observer for the splashscreen hidden/visible events. */
    public void addObserver(SplashscreenObserver observer) {
        mObservers.addObserver(observer);
    }

    /** Deregister an observer for the splashscreen hidden/visible events. */
    public void removeObserver(SplashscreenObserver observer) {
        mObservers.removeObserver(observer);
    }

    private void notifyTranslucencyRemoved() {
        for (SplashscreenObserver observer : mObservers) {
            observer.onTranslucencyRemoved();
        }
    }

    private void notifySplashscreenHidden(long startTimestamp, long endTimestmap) {
        for (SplashscreenObserver observer : mObservers) {
            observer.onSplashscreenHidden(startTimestamp, endTimestmap);
        }
        mObservers.clear();
    }

    @RequiresNonNull("mParentView")
    private void recordTraceEventsShowedSplash() {
        SingleShotOnDrawListener.install(
                mParentView, () -> TraceEvent.startAsync("SplashScreen.visible", hashCode()));
    }

    private void recordTraceEventsStartedHidingSplash() {
        TraceEvent.startAsync("SplashScreen.hidingAnimation", hashCode());
    }

    @RequiresNonNull("mParentView")
    private void recordTraceEventsFinishedHidingSplash() {
        TraceEvent.finishAsync("SplashScreen.hidingAnimation", hashCode());
        SingleShotOnDrawListener.install(
                mParentView,
                () -> TraceEvent.finishAsync("WebappSplashScreen.visible", hashCode()));
    }
}
