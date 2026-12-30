// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.base;

import static androidx.annotation.VisibleForTesting.PRIVATE;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.PendingIntent;
import android.content.ComponentCallbacks;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.graphics.Rect;
import android.graphics.Region;
import android.os.Build;
import android.os.IBinder;
import android.os.Process;
import android.os.SystemClock;
import android.util.ArraySet;
import android.util.TypedValue;
import android.view.Display;
import android.view.FrameRateVelocityPoint;
import android.view.KeyEvent;
import android.view.Surface;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.window.TrustedPresentationThresholds;

import androidx.annotation.RequiresApi;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.CalledByNativeForTesting;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.AconfigFlaggedApiDelegate;
import org.chromium.base.ActivityState;
import org.chromium.base.ApiCompatibilityUtils;
import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.Log;
import org.chromium.base.ObserverList;
import org.chromium.base.PackageManagerUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TraceEvent;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.lifetime.LifetimeAssert;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.display.DisplayAndroid;
import org.chromium.ui.display.DisplayAndroid.DisplayAndroidObserver;
import org.chromium.ui.display.DisplayUtil;
import org.chromium.ui.gfx.OverlayTransform;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.insets.InsetObserver.WindowInsetObserver;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManagerBridge.NativeModalDialogManagerBridge;
import org.chromium.ui.permissions.AndroidPermissionDelegate;
import org.chromium.ui.permissions.PermissionCallback;
import org.chromium.ui.widget.Toast;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Set;
import java.util.concurrent.TimeUnit;
import java.util.function.Consumer;

/** The window base class that has the minimum functionality. */
@JNINamespace("ui")
@NullMarked
public class WindowAndroid
        implements AndroidPermissionDelegate,
                DisplayAndroidObserver,
                View.OnAttachStateChangeListener,
                Destroyable {
    private static final String TAG = "WindowAndroid";
    private static final ImmutableWeakReference<Activity> NULL_ACTIVITY_WEAK_REF =
            new ImmutableWeakReference<>(null);

    // Arbitrary error margin to account for cases where the display's refresh rate might not
    // exactly match the target rate.
    private static final float MAX_REFRESH_RATE_DELTA = 2.f;

    private static final long PERIODIC_METRIC_DELAY_MS = TimeUnit.MINUTES.toMillis(5);

    private static int sOccludedCount;

    private static long sTotalOccludedPixels;
    private static long sAccumulatedPixelMilliseconds;
    private static long sLastPixelUpdateTimeMs;

    private static void updateAccumulatedPixelMilliseconds() {
        long now = SystemClock.uptimeMillis();
        if (sLastPixelUpdateTimeMs > 0) {
            sAccumulatedPixelMilliseconds += sTotalOccludedPixels * (now - sLastPixelUpdateTimeMs);
        }
        sLastPixelUpdateTimeMs = now;
    }

    private static final Runnable PERIODIC_METRICS_TASK =
            new Runnable() {
                @Override
                public void run() {
                    // TODO(crbug.com/488882847): Rename to non-experimental once occlusion
                    // experiments are
                    // complete.
                    RecordHistogram.recordCount100Histogram(
                            "Android.Window.OcclusionExperimental.OccludedCount", sOccludedCount);

                    updateAccumulatedPixelMilliseconds();
                    // Convert from milliseconds to seconds, and pixels to megapixels.
                    float megapixelSeconds = (sAccumulatedPixelMilliseconds / 1000f) / 1_000_000f;
                    RecordHistogram.recordCount100000Histogram(
                            "Android.Window.OcclusionExperimental.SavedRenderingPer5Minutes",
                            Math.round(megapixelSeconds));
                    sAccumulatedPixelMilliseconds = 0;

                    RecordHistogram.recordCount1000Histogram(
                            "Android.Window.OcclusionExperimental.TotalOccludedMegapixels",
                            Math.round(sTotalOccludedPixels / 1_000_000f));

                    ThreadUtils.postOnUiThreadDelayed(this, PERIODIC_METRIC_DELAY_MS);
                }
            };

    private static boolean sPeriodicMetricsRunning;

    @VisibleForTesting
    static void postPeriodicMetricRunner() {
        ThreadUtils.postOnUiThreadDelayed(PERIODIC_METRICS_TASK, PERIODIC_METRIC_DELAY_MS);
    }

    public static void resetPeriodicMetricsForTesting() {
        sOccludedCount = 0;
        sTotalOccludedPixels = 0;
        sAccumulatedPixelMilliseconds = 0;
        sLastPixelUpdateTimeMs = 0;
        sPeriodicMetricsRunning = false;
        ThreadUtils.getUiThreadHandler().removeCallbacks(PERIODIC_METRICS_TASK);
    }

    // Constants that must be consistent with ui_controls::KeyEventType in C++.
    private static final int KEY_EVENT_TYPE_KEY_PRESS = 1;
    private static final int KEY_EVENT_TYPE_KEY_RELEASE = 2;

    private final @Nullable LifetimeAssert mLifetimeAssert;
    private @Nullable IntentRequestTrackerImpl mIntentRequestTracker;

    private @Nullable KeyboardVisibilityDelegate mKeyboardVisibilityDelegate;

    private @Nullable InsetObserver mInsetObserver;

    // Native pointer to the c++ WindowAndroid object.
    private long mNativeWindowAndroid;
    private DisplayAndroid mDisplayAndroid;

    // A string used as a key to store intent errors in a bundle
    static final String WINDOW_CALLBACK_ERRORS = "window_callback_errors";

    // Error code returned when an Intent fails to start an Activity.
    public static final int START_INTENT_FAILURE = -1;

    // Set in `destroy()` call to record the stack the call.
    private @Nullable RuntimeException mDestroyStack;

    // We use a weak reference here to prevent this from leaking in WebView.
    private final ImmutableWeakReference<Context> mContextRef;

    private @Nullable ComponentCallbacks mComponentCallbacks;

    // We track all animations over content and provide a drawing placeholder for them.
    // ArraySet avoids heap entry overhead for tracking the small active animation set.
    private final Set<Animator> mAnimationsOverContent = new ArraySet<>();
    private @Nullable View mAnimationPlaceholderView;

    /** A mechanism for observing and updating the application window's bottom inset. */
    private final ApplicationViewportInsetTracker mApplicationBottomInsetSupplier =
            new ApplicationViewportInsetTracker();

    private @Nullable AndroidPermissionDelegate mPermissionDelegate;

    // List of display modes with the same dimensions as the current mode but varying refresh rate.
    private @Nullable List<Display.Mode> mSupportedRefreshRateModes;

    // A container for UnownedUserData objects that are not owned by, but can be accessed through
    // WindowAndroid.
    private final UnownedUserDataHost mUnownedUserDataHost = new UnownedUserDataHost();

    private float mRefreshRate;
    private boolean mHasFocus = true;
    private @Nullable OverlayTransformApiHelper mOverlayTransformApiHelper;

    private @Nullable View mPointerLockingView;
    private @Nullable View mPointerLockChangeView;
    private View.@Nullable OnFocusChangeListener mPointerLockingViewFocusChangeListener;
    private View.@Nullable OnFocusChangeListener mPointerLockingViewPrvFocusChangeListener;

    // The information required to draw a replica of the progress bar drawn in
    // java UI in composited UI.
    public static class ProgressBarConfig {
        // The background color of the progress bar.
        public int backgroundColor;
        // The height of both the progress indicator and the background.
        public int heightPhysical;
        // The color of the progress indicator.
        public int color;
        // The hairline drawn underneath the bottom edge of the progress bar.
        public int hairlineHeightPhysical;
        // The color of the hairline.
        public int hairlineColor;

        public interface Provider {
            ProgressBarConfig getProgressBarConfig();
        }
    }

    private ProgressBarConfig.@Nullable Provider mProgressBarConfigProvider;

    /** An interface to notify listeners of the changes in activity state. */
    public interface ActivityStateObserver {
        /** Called when the activity goes into paused state. */
        default void onActivityPaused() {}

        /** Called when the activity top status is changed. */
        default void onActivityTopResumedChanged(boolean isTopResumedActivity) {}

        /** Called when the activity goes into resumed state. */
        default void onActivityResumed() {}

        /** Called when the activity goes into stopped state. */
        default void onActivityStopped() {}

        /** Called when the activity goes into destroyed state. */
        default void onActivityDestroyed() {}
    }

    private final ObserverList<ActivityStateObserver> mActivityStateObservers =
            new ObserverList<>();

    /** An interface to notify listeners of the changes in selection handles state. */
    public interface SelectionHandlesObserver {
        /** Called when the selection handles state changes. */
        void onSelectionHandlesStateChanged(boolean active);
    }

    private boolean mSelectionHandlesActive;
    private final ObserverList<SelectionHandlesObserver> mSelectionHandlesObservers =
            new ObserverList<>();

    /** Interface for delegating keyboard events. */
    public interface KeyboardShortcutsDelegate {
        /**
         * Called before a keyboard event is dispatched to the page.
         *
         * @param event The KeyEvent to handle.
         * @return The {@link KeyEventPreHandleResult} indicating whether the event was handled, not
         *     handled, or is a non-reserved shortcut.
         */
        @KeyEventPreHandleResult
        int preHandleKeyboardEvent(KeyEvent event);

        /**
         * Called to handle a keyboard event if it wasn't handled by the page.
         *
         * @param event The KeyEvent to handle.
         * @return true if the event was handled and should be consumed.
         */
        boolean handleKeyboardEvent(KeyEvent event);
    }

    private @Nullable KeyboardShortcutsDelegate mKeyboardShortcutsDelegate;

    private boolean mAllowChangeRefreshRate;

    /** Gets the view for readback. */
    public @Nullable View getReadbackView() {
        return null;
    }

    private @Nullable ModalDialogManager mModalDialogManagerForTesting;

    private @Nullable Consumer<Boolean> mTrustedPresentationOcclusionObserver;

    private final boolean mOcclusionTrackingAllowed;

    // Whether occlusion is actually tracked for this window.
    private boolean mIsOcclusionTracked;

    /** True when this window is occluded. */
    private final SettableNonNullObservableSupplier<Boolean> mOcclusionSupplier =
            ObservableSuppliers.createNonNull(false);

    private boolean mIsOccluded;
    private long mOcclusionStartTimeMs;
    private long mTotalOccludedTimeMs;
    private long mOccludedPixels;
    private final long mCreationTimeMs;

    private @Nullable WindowAndroidOcclusionMetrics mWindowAndroidOcclusionMetrics;

    private boolean mIsTopResumedActivity;
    private final boolean mActivityTopResumedSupported;

    private @Nullable WindowInsetObserver mWindowInsetObserver;
    private @Nullable Rect mLastWindowBounds;

    /**
     * @param context The application {@link Context}.
     * @param occlusionTrackingAllowed Whether occlusion tracking is allowed.
     */
    public WindowAndroid(Context context, boolean occlusionTrackingAllowed) {
        this(
                context,
                DisplayAndroid.getNonMultiDisplay(context),
                /* activityTopResumedSupported= */ false,
                occlusionTrackingAllowed);
    }

    protected WindowAndroid(
            Context context,
            boolean activityTopResumedSupported,
            IntentRequestTracker tracker,
            @Nullable InsetObserver insetObserver,
            boolean occlusionTrackingAllowed) {
        this(
                context,
                DisplayAndroid.getNonMultiDisplay(context),
                activityTopResumedSupported,
                occlusionTrackingAllowed);
        mIntentRequestTracker = (IntentRequestTrackerImpl) tracker;
        mInsetObserver = insetObserver;
        mApplicationBottomInsetSupplier.setInsetObserver(mInsetObserver);
        if (mInsetObserver != null && Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            mWindowInsetObserver =
                    new WindowInsetObserver() {
                        @Override
                        public void onInsetChanged() {
                            maybeSendWindowPositionChangedEventToNative();
                        }
                    };
            mInsetObserver.addObserver(mWindowInsetObserver);
        }
    }

    /**
     * @param context The application {@link Context}.
     * @param activityTopResumedSupported If you enable this, you are committed to notify every
     *     onTopResumedActivityChanged() on the Activity owning the WindowAndroid. If this is not
     *     enabled, WindowAndroid assumes the activity is in the top when it is resumed.
     * @param display The application {@link DisplayAndroid}.
     * @param occlusionTrackingAllowed Whether occlusion tracking is allowed.
     */
    @SuppressLint("UseSparseArrays")
    protected WindowAndroid(
            Context context,
            DisplayAndroid display,
            boolean activityTopResumedSupported,
            boolean occlusionTrackingAllowed) {

        // When the first occlusion tracked window is created, start periodic metrics collection.
        if (occlusionTrackingAllowed
                && UiAndroidFeatureList.sAndroidWindowOcclusion.isEnabled()
                && !sPeriodicMetricsRunning) {
            sPeriodicMetricsRunning = true;
            postPeriodicMetricRunner();
        }

        mLifetimeAssert = LifetimeAssert.create(this);
        mCreationTimeMs = SystemClock.uptimeMillis();
        // context does not have the same lifetime guarantees as an application context so we can't
        // hold a strong reference to it.
        assert context != null : "Context when creating WindowAndroid must not be null.";
        mContextRef = new ImmutableWeakReference<>(context);

        mDisplayAndroid = display;
        // Observe current display property changes (for same display ID).
        mDisplayAndroid.addObserver(this);

        if (context != null && UiAndroidFeatureList.sAndroidUpdateDisplayForContext.isEnabled()) {
            mComponentCallbacks =
                    new ComponentCallbacks() {
                        @Override
                        public void onConfigurationChanged(Configuration newConfig) {
                            updateDisplayForContext();
                        }

                        @Override
                        public void onLowMemory() {}
                    };

            context.registerComponentCallbacks(mComponentCallbacks);
        }

        // Disable refresh rate change on TV platforms and external displays, as it may cause black
        // screen flicker/blanking due to display mode changes.
        mAllowChangeRefreshRate = computeAllowChangeRefreshRate(context);

        // Multiple refresh rate support is only available on M+.
        recomputeSupportedRefreshRates();

        // Configuration.isDisplayServerWideColorGamut must be queried from the window's context.
        // TODO(boliu): Observe configuration changes to update the value of isScreenWideColorGamut.
        if (ContextUtils.activityFromContext(context) != null) {
            Configuration configuration = context.getResources().getConfiguration();
            boolean isScreenWideColorGamut = configuration.isScreenWideColorGamut();
            display.updateIsDisplayServerWideColorGamut(isScreenWideColorGamut);
        }

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S_V2) {
            mOverlayTransformApiHelper = OverlayTransformApiHelper.create(this);
        }

        mOcclusionTrackingAllowed = occlusionTrackingAllowed;
        maybeTrackOcclusionWithTrustedPresentationApi();

        mActivityTopResumedSupported = activityTopResumedSupported;
    }

    @Override
    public void onViewAttachedToWindow(View v) {
        maybeRegisterTrustedPresentationObserver(v.getWindowToken());
    }

    @Override
    public void onViewDetachedFromWindow(View v) {
        maybeUnregisterTrustedPresentationObserver();
    }

    private boolean shouldTrackOcclusionWithTrustedPresentationApi() {
        if (!mOcclusionTrackingAllowed) {
            return false;
        }

        AconfigFlaggedApiDelegate delegate = AconfigFlaggedApiDelegate.getInstance();
        if (delegate == null
                || !delegate.isStrictOcclusionAvailable()
                || !UiAndroidFeatureList.sAndroidWindowOcclusion.isEnabled()) {
            return false;
        }

        String mode = UiAndroidFeatureList.sAndroidWindowOcclusionTrackingMode.getValue();
        return "trusted_presentation_strict_mode".equals(mode) || "auto".equals(mode);
    }

    private void maybeTrackOcclusionWithTrustedPresentationApi() {
        if (!shouldTrackOcclusionWithTrustedPresentationApi()) {
            return;
        }

        var decorView = getDecorView();
        assert decorView != null;

        // If the decor view is already attached to the window the listener won't be called.
        // In this case, the window token exists so we can register the occlusion observer.
        if (decorView.isAttachedToWindow()) {
            maybeRegisterTrustedPresentationObserver(getWindowToken());
        }
        decorView.addOnAttachStateChangeListener(this);
    }

    @SuppressWarnings("NewApi")
    private void maybeRegisterTrustedPresentationObserver(@Nullable IBinder windowToken) {
        assert mTrustedPresentationOcclusionObserver == null;

        Context context = assumeNonNull(getContext().get());
        WindowManager wm = (WindowManager) context.getSystemService(Context.WINDOW_SERVICE);

        AconfigFlaggedApiDelegate delegate = AconfigFlaggedApiDelegate.getInstance();
        assert delegate != null;
        TrustedPresentationThresholds thresholds =
                delegate.createTrustedPresentationThresholdsStrictMode(
                        Float.MIN_VALUE, Float.MIN_VALUE, 1);
        assert thresholds != null;

        mTrustedPresentationOcclusionObserver =
                new Consumer<>() {
                    @Override
                    public void accept(Boolean visible) {
                        if (mTrustedPresentationOcclusionObserver != this) return;
                        updateOcclusionState(!visible, null);
                    }
                };

        assert windowToken != null;
        wm.registerTrustedPresentationListener(
                windowToken,
                thresholds,
                (r) -> {
                    PostTask.postTask(TaskTraits.UI_DEFAULT, r);
                },
                mTrustedPresentationOcclusionObserver);

        mIsOcclusionTracked = true;
    }

    @SuppressWarnings("NewApi")
    private void maybeUnregisterTrustedPresentationObserver() {
        assert mTrustedPresentationOcclusionObserver != null;

        Context context = assumeNonNull(getContext().get());
        WindowManager wm = (WindowManager) context.getSystemService(Context.WINDOW_SERVICE);
        wm.unregisterTrustedPresentationListener(mTrustedPresentationOcclusionObserver);

        mTrustedPresentationOcclusionObserver = null;
        updateOcclusionState(false, null);
    }

    /** A supplier that returns whether the window is occluded or not. */
    public NonNullObservableSupplier<Boolean> getOcclusionSupplier() {
        return mOcclusionSupplier;
    }

    @CalledByNative
    /* package */ boolean isOccluded() {
        return mIsOcclusionTracked
                && mIsOccluded
                && UiAndroidFeatureList.sAndroidWindowOcclusionOptimizations.getValue();
    }

    /** Returns whether occlusion tracking is allowed for this window. */
    public boolean isOcclusionTrackingAllowed() {
        return mOcclusionTrackingAllowed;
    }

    /**
     * Sets whether occlusion is tracked for this window.
     *
     * @param isOcclusionTracked Whether occlusion is tracked for this window.
     */
    public void setIsOcclusionTracked(boolean isOcclusionTracked) {
        ThreadUtils.assertOnUiThread();
        assert !shouldTrackOcclusionWithTrustedPresentationApi();
        if (!isOcclusionTracked && mIsOccluded) {
            setOccluded(false, null, null);
        }
        mIsOcclusionTracked = isOcclusionTracked;
    }

    /**
     * Sets whether the window is occluded.
     *
     * @param isOccluded Whether the window is occluded.
     * @param windowBounds The screen bounds of the window in absolute screen coordinates in pixels,
     *     or null if unknown.
     * @param visibleRegion The visible region of the window in absolute screen coordinates in
     *     pixels, or null if unknown. The meaning of null changes depending on if isOccluded is
     *     true or false. When isOccluded is true, a null region is interpreted as the window being
     *     fully occluded. If isOccluded is false, a null region is interpreted as the window being
     *     fully visible.
     */
    public void setOccluded(
            boolean isOccluded, @Nullable Rect windowBounds, @Nullable Region visibleRegion) {
        ThreadUtils.assertOnUiThread();
        // If the Trusted Presentation API is already tracking occlusion, it takes precedence.
        if (!mOcclusionTrackingAllowed
                || !mIsOcclusionTracked
                || shouldTrackOcclusionWithTrustedPresentationApi()) {
            return;
        }

        if (mWindowAndroidOcclusionMetrics == null) {
            mWindowAndroidOcclusionMetrics = new WindowAndroidOcclusionMetrics();
        }
        mWindowAndroidOcclusionMetrics.onOcclusionStateChanged(isOccluded, visibleRegion);

        updateOcclusionState(isOccluded, windowBounds);
    }

    private void updateMetricsOnOccluded(@Nullable Rect windowBounds) {
        updateAccumulatedPixelMilliseconds();

        mOccludedPixels =
                windowBounds == null ? 0 : (long) windowBounds.width() * windowBounds.height();
        sTotalOccludedPixels += mOccludedPixels;
        mOcclusionStartTimeMs = SystemClock.uptimeMillis();
        sOccludedCount++;
    }

    private void updateMetricsOnUnoccluded() {
        // The window wasn't occluded to begin with. Nothing to do.
        if (mOcclusionStartTimeMs == 0) return;

        updateAccumulatedPixelMilliseconds();

        long durationMs = SystemClock.uptimeMillis() - mOcclusionStartTimeMs;
        // TODO(488882847): Rename to non-experimental once occlusion experiments are
        // complete.
        RecordHistogram.recordLongTimesHistogram(
                "Android.Window.OcclusionExperimental.Duration", durationMs);
        mTotalOccludedTimeMs += durationMs;
        mOcclusionStartTimeMs = 0;
        sOccludedCount--;
        sTotalOccludedPixels -= mOccludedPixels;
        assert sTotalOccludedPixels >= 0;
        mOccludedPixels = 0;
    }

    private void updateOcclusionState(boolean isOccluded, @Nullable Rect windowBounds) {
        if (mIsOccluded == isOccluded) return;
        mIsOccluded = isOccluded;

        // This feature param allows for collecting occlusion metrics without applying any
        // optimizations to the window. Only set the supplier if the optimizations are enabled.
        if (UiAndroidFeatureList.sAndroidWindowOcclusionOptimizations.getValue()) {
            mOcclusionSupplier.set(isOccluded);
            if (mNativeWindowAndroid != 0) {
                WindowAndroidJni.get().onOcclusionChanged(mNativeWindowAndroid, isOccluded);
            }
        }

        if (isOccluded) {
            updateMetricsOnOccluded(windowBounds);
        } else {
            updateMetricsOnUnoccluded();
        }
    }

    private static boolean isInternalDisplay(Context context) {
        // TODO(b/521980379): Evaluate migrating to DisplayAndroid#isInternal for external display
        // check.
        return DisplayUtil.isContextInDefaultDisplay(context);
    }

    private static boolean computeAllowChangeRefreshRate(Context context) {
        return !DeviceInfo.isTV() && isInternalDisplay(context);
    }

    @CalledByNativeForTesting
    private static long createForTesting() {
        WindowAndroid windowAndroid =
                new WindowAndroid(
                        ContextUtils.getApplicationContext(),
                        /* occlusionTrackingAllowed= */ false);
        // |windowAndroid.getNativePointer()| creates native WindowAndroid object
        // which stores a global ref to |windowAndroid|. Therefore |windowAndroid|
        // is not immediately eligible for gc.
        return windowAndroid.getNativePointer();
    }

    @CalledByNative
    private void clearNativePointer() {
        mNativeWindowAndroid = 0;
    }

    /** Set the delegate that will handle android permissions requests. */
    public void setAndroidPermissionDelegate(AndroidPermissionDelegate delegate) {
        mPermissionDelegate = delegate;
    }

    /** Gets the {@link IntentRequestTracker} associated with the WindowAndroid's activity. */
    public final @Nullable IntentRequestTracker getIntentRequestTracker() {
        if (mIntentRequestTracker == null) {
            Log.w(
                    TAG,
                    "Cannot get IntentRequestTracker as the WindowAndroid is neither "
                            + "a ActivityWindowAndroid or a FragmentWindowAndroid.");
        }
        return mIntentRequestTracker;
    }

    /** Set the provider to pull the progress bar config from */
    public final void setProgressBarConfigProvider(ProgressBarConfig.Provider provider) {
        mProgressBarConfigProvider = provider;
    }

    /**
     * Shows an intent and returns the results to the callback object.
     *
     * @param intent The PendingIntent that needs to be shown.
     * @param callback The object that will receive the results for the intent.
     * @param errorId The ID of error string to be shown if activity is paused before intent
     *     results, or null if no message is required.
     * @return Whether the intent was shown.
     */
    public boolean showIntent(
            PendingIntent intent, @Nullable IntentCallback callback, @Nullable Integer errorId) {
        if (mIntentRequestTracker == null) {
            Log.d(TAG, "Can't show intent as context is not an Activity: %s", intent);
            return false;
        }
        return mIntentRequestTracker.showCancelableIntent(intent, callback, errorId) >= 0;
    }

    /**
     * Shows an intent and returns the results to the callback object.
     *
     * @param intent The intent that needs to be shown.
     * @param callback The object that will receive the results for the intent.
     * @param errorId The ID of error string to be shown if activity is paused before intent
     *     results, or null if no message is required.
     * @return Whether the intent was shown.
     */
    public boolean showIntent(
            @Nullable Intent intent, @Nullable IntentCallback callback, @Nullable Integer errorId) {
        if (mIntentRequestTracker == null) {
            Log.d(TAG, "Can't show intent as context is not an Activity: %s", intent);
            return false;
        }
        return mIntentRequestTracker.showCancelableIntent(intent, callback, errorId) >= 0;
    }

    /**
     * Shows an intent that could be canceled and returns the results to the callback object.
     *
     * @param intent The PendingIntent that needs to be shown.
     * @param callback The object that will receive the results for the intent.
     * @param errorId The ID of error string to be shown if activity is paused before intent
     *     results, or null if no message is required.
     * @return A non-negative request code that could be used for finishActivity, or
     *     START_INTENT_FAILURE if failed.
     */
    public int showCancelableIntent(
            PendingIntent intent, @Nullable IntentCallback callback, @Nullable Integer errorId) {
        if (mIntentRequestTracker == null) {
            Log.d(TAG, "Can't show intent as context is not an Activity: %s", intent);
            return START_INTENT_FAILURE;
        }
        return mIntentRequestTracker.showCancelableIntent(intent, callback, errorId);
    }

    /**
     * Shows an intent that could be canceled and returns the results to the callback object.
     *
     * @param intent The intent that needs to be shown.
     * @param callback The object that will receive the results for the intent.
     * @param errorId The ID of error string to be shown if activity is paused before intent
     *     results, or null if no message is required.
     * @return A non-negative request code that could be used for finishActivity, or
     *     START_INTENT_FAILURE if failed.
     */
    public int showCancelableIntent(
            Intent intent, @Nullable IntentCallback callback, @Nullable Integer errorId) {
        if (mIntentRequestTracker == null) {
            Log.d(TAG, "Can't show intent as context is not an Activity: %s", intent);
            return START_INTENT_FAILURE;
        }
        return mIntentRequestTracker.showCancelableIntent(intent, callback, errorId);
    }

    public int showCancelableIntent(
            Callback<Integer> intentTrigger,
            @Nullable IntentCallback callback,
            @Nullable Integer errorId) {
        if (mIntentRequestTracker == null) {
            Log.d(TAG, "Can't show intent as context is not an Activity");
            return START_INTENT_FAILURE;
        }
        return mIntentRequestTracker.showCancelableIntent(intentTrigger, callback, errorId);
    }

    /**
     * Force finish another activity that you had previously started with showCancelableIntent.
     *
     * @param requestCode The request code returned from showCancelableIntent.
     */
    public void cancelIntent(int requestCode) {
        if (mIntentRequestTracker == null) {
            Log.d(TAG, "Can't cancel intent as context is not an Activity: %d", requestCode);
            return;
        }
        mIntentRequestTracker.cancelIntent(requestCode);
    }

    /**
     * Removes a callback from the list of pending intents, so that nothing happens if/when the
     * result for that intent is received.
     *
     * @param callback The object that should have received the results
     * @return True if the callback was removed, false if it was not found.
     */
    public boolean removeIntentCallback(IntentCallback callback) {
        if (mIntentRequestTracker == null) return false;
        return mIntentRequestTracker.removeIntentCallback(callback);
    }

    /**
     * Determine whether access to a particular permission is granted.
     *
     * @param permission The permission whose access is to be checked.
     * @return Whether access to the permission is granted.
     */
    @CalledByNative
    @Override
    public boolean hasPermission(@JniType("std::string") String permission) {
        if (mPermissionDelegate != null) return mPermissionDelegate.hasPermission(permission);

        return ApiCompatibilityUtils.checkPermission(
                        ContextUtils.getApplicationContext(),
                        permission,
                        Process.myPid(),
                        Process.myUid())
                == PackageManager.PERMISSION_GRANTED;
    }

    /**
     * Determine whether the specified permission can be requested.
     *
     * <p>A permission can be requested in the following states: 1.) Default un-granted state,
     * permission can be requested 2.) Permission previously requested but denied by the user, but
     * the user did not select "Never ask again".
     *
     * @param permission The permission name.
     * @return Whether the requesting the permission is allowed.
     */
    @CalledByNative
    @Override
    public boolean canRequestPermission(@JniType("std::string") String permission) {
        if (mPermissionDelegate != null) {
            return mPermissionDelegate.canRequestPermission(permission);
        }

        Log.w(
                TAG,
                "Cannot determine the request permission state as the context "
                        + "is not an Activity");
        assert false
                : "Failed to determine the request permission state using a WindowAndroid "
                        + "without an Activity";
        return false;
    }

    /**
     * Determine whether the specified permission is revoked by policy.
     *
     * @param permission The permission name.
     * @return Whether the permission is revoked by policy and the user has no ability to change it.
     */
    @Override
    public boolean isPermissionRevokedByPolicy(String permission) {
        if (mPermissionDelegate != null) {
            return mPermissionDelegate.isPermissionRevokedByPolicy(permission);
        }

        Log.w(
                TAG,
                "Cannot determine the policy permission state as the context "
                        + "is not an Activity");
        assert false
                : "Failed to determine the policy permission state using a WindowAndroid "
                        + "without an Activity";
        return false;
    }

    /**
     * Requests the specified permissions are granted for further use.
     * @param permissions The list of permissions to request access to.
     * @param callback The callback to be notified whether the permissions were granted.
     */
    @Override
    public void requestPermissions(String[] permissions, PermissionCallback callback) {
        if (mPermissionDelegate != null) {
            mPermissionDelegate.requestPermissions(permissions, callback);
            return;
        }

        Log.w(TAG, "Cannot request permissions as the context is not an Activity");
        assert false : "Failed to request permissions using a WindowAndroid without an Activity";
    }

    @Override
    public boolean handlePermissionResult(
            int requestCode, String[] permissions, int[] grantResults) {
        if (mPermissionDelegate != null) {
            return mPermissionDelegate.handlePermissionResult(
                    requestCode, permissions, grantResults);
        }
        return false;
    }

    @Override
    public boolean shouldShowRequestPermissionRationale(String permission) {
        return mPermissionDelegate != null
                && mPermissionDelegate.shouldShowRequestPermissionRationale(permission);
    }

    /**
     * Displays an error message with a provided error message string.
     * @param error The error message string to be displayed.
     */
    public static void showError(String error) {
        if (error != null) {
            Toast.makeText(ContextUtils.getApplicationContext(), error, Toast.LENGTH_SHORT).show();
        }
    }

    /**
     * Displays an error message from the given resource id.
     * @param resId The error message string's resource id.
     */
    public static void showError(int resId) {
        showError(ContextUtils.getApplicationContext().getString(resId));
    }

    /** Broadcasts the given intent to all interested BroadcastReceivers. */
    public void sendBroadcast(Intent intent) {
        ContextUtils.getApplicationContext().sendBroadcast(intent);
    }

    /**
     * @return DisplayAndroid instance belong to this window.
     */
    public DisplayAndroid getDisplay() {
        return mDisplayAndroid;
    }

    /**
     * @return A reference to owning Activity.  The returned WeakReference will never be null, but
     *         the contained Activity can be null (either if it has been garbage collected or if
     *         this is in the context of a WebView that was not created using an Activity).
     *         The returned WeakReference is immutable and calling clear will throw an exception.
     */
    public WeakReference<Activity> getActivity() {
        return NULL_ACTIVITY_WEAK_REF;
    }

    /**
     * @return The application context for this activity.
     */
    public Context getApplicationContext() {
        return ContextUtils.getApplicationContext();
    }

    /**
     * Notify any observers that the visibility of the Android Window associated
     * with this Window has changed.
     * @param visible whether the View is visible.
     */
    public void onVisibilityChanged(boolean visible) {
        if (mNativeWindowAndroid == 0) return;
        WindowAndroidJni.get().onVisibilityChanged(mNativeWindowAndroid, visible);
    }

    /**
     * For window instances associated with an activity, notifies any listeners that the activity
     * has been stopped.
     */
    protected void onActivityStopped() {
        if (mNativeWindowAndroid == 0) return;
        for (ActivityStateObserver observer : mActivityStateObservers) observer.onActivityStopped();
        WindowAndroidJni.get().onActivityStopped(mNativeWindowAndroid);
    }

    /**
     * For window instances associated with an activity, notifies any listeners
     * that the activity has been started.
     */
    protected void onActivityStarted() {
        if (mNativeWindowAndroid == 0) return;
        WindowAndroidJni.get().onActivityStarted(mNativeWindowAndroid);
    }

    protected void onActivityPaused() {
        if (!mActivityTopResumedSupported) {
            onActivityTopResumedChanged(false);
        }
        for (ActivityStateObserver observer : mActivityStateObservers) {
            observer.onActivityPaused();
        }
    }

    /**
     * For window instances associated with an activity, notifies any listeners that the activity's
     * top resumed state is changed.
     */
    public void onActivityTopResumedChanged(boolean isTopResumedActivity) {
        mIsTopResumedActivity = isTopResumedActivity;
        for (ActivityStateObserver observer : mActivityStateObservers) {
            observer.onActivityTopResumedChanged(isTopResumedActivity);
        }
    }

    protected void onActivityResumed() {
        /**
         * Update the display for context to make sure the display ID is up to date. Activity could
         * be stopped and resumed without any configuration change when disconnected/reconnected to
         * a display. DisplayId may change during reconnect (see crbug.com/444627601). Note: Webview
         * does not invoke these activity events, so this will not be called for Webview.
         */
        if (UiAndroidFeatureList.sAndroidUpdateDisplayForContext.isEnabled()) {
            updateDisplayForContext();
        }

        for (ActivityStateObserver observer : mActivityStateObservers) {
            observer.onActivityResumed();
        }
        if (!mActivityTopResumedSupported) {
            onActivityTopResumedChanged(true);
        }
    }

    protected void onActivityDestroyed() {
        for (ActivityStateObserver observer : mActivityStateObservers) {
            observer.onActivityDestroyed();
        }
    }

    /** Adds a new {@link ActivityStateObserver} instance. */
    public void addActivityStateObserver(ActivityStateObserver observer) {
        assert !mActivityStateObservers.hasObserver(observer);
        mActivityStateObservers.addObserver(observer);
    }

    /** Removes a new {@link ActivityStateObserver} instance. */
    public void removeActivityStateObserver(ActivityStateObserver observer) {
        assert mActivityStateObservers.hasObserver(observer);
        mActivityStateObservers.removeObserver(observer);
    }

    public void addSelectionHandlesObserver(SelectionHandlesObserver observer) {
        assert !mSelectionHandlesObservers.hasObserver(observer);
        mSelectionHandlesObservers.addObserver(observer);
        observer.onSelectionHandlesStateChanged(mSelectionHandlesActive);
    }

    public void removeSelectionHandlesObserver(SelectionHandlesObserver observer) {
        assert mSelectionHandlesObservers.hasObserver(observer);
        mSelectionHandlesObservers.removeObserver(observer);
    }

    /** Removes a new {@link ActivityStateObserver} instance. */
    @CalledByNative
    private void onSelectionHandlesStateChanged(boolean active) {
        mSelectionHandlesActive = active;
        for (SelectionHandlesObserver observer : mSelectionHandlesObservers) {
            observer.onSelectionHandlesStateChanged(active);
        }
    }

    @CalledByNative
    private int[] getProgressBarConfig() {
        int[] result = new int[5];

        if (mProgressBarConfigProvider == null) {
            Arrays.fill(result, 0);
            return result;
        }

        ProgressBarConfig config = mProgressBarConfigProvider.getProgressBarConfig();
        result[0] = config.backgroundColor;
        result[1] = config.heightPhysical;
        result[2] = config.color;
        result[3] = config.hairlineHeightPhysical;
        result[4] = config.hairlineColor;
        return result;
    }

    public boolean isTopResumedActivity() {
        return mIsTopResumedActivity;
    }

    public boolean isActivityTopResumedSupported() {
        return mActivityTopResumedSupported;
    }

    /**
     * @return Current state of the associated {@link Activity}. Can be overridden to return the
     *     correct state. {@code ActivityState.DESTROYED} by default.
     */
    @ActivityState
    public int getActivityState() {
        return ActivityState.DESTROYED;
    }

    /** An interface that intent callback objects have to implement. */
    public interface IntentCallback {
        /**
         * Handles the data returned by the requested intent.
         *
         * @param resultCode Result code of the requested intent.
         * @param data The data returned by the intent.
         */
        void onIntentCompleted(int resultCode, @Nullable Intent data);
    }

    /**
     * Tests that an activity is available to handle the passed in intent.
     * @param  intent The intent to check.
     * @return True if an activity is available to process this intent when started, meaning that
     *         Context.startActivity will not throw ActivityNotFoundException.
     */
    public boolean canResolveActivity(Intent intent) {
        return PackageManagerUtils.canResolveActivity(intent);
    }

    /**
     * Returns the ModalDialogManager to be used with this window.
     *
     * @return a {@link ModalDialogManager} for this window, or null if there is none.
     */
    public @Nullable ModalDialogManager getModalDialogManager() {
        // Will always be null except for some tests.
        return mModalDialogManagerForTesting;
    }

    /** Set the ModalDialogManager for testing. */
    @CalledByNativeForTesting
    private void setModalDialogManagerForTesting(ModalDialogManager modalDialogManager) {
        mModalDialogManagerForTesting = modalDialogManager;
    }

    @CalledByNativeForTesting
    private boolean sendKeyEventsForTesting(
            int code,
            int keyEventTypes,
            boolean shift,
            boolean control,
            boolean alt,
            boolean meta) {

        Activity activity = ContextUtils.activityFromContext(mContextRef.get());
        if (activity == null || activity.isFinishing()) {
            return false;
        }

        long downTime = System.currentTimeMillis();
        int metaState =
                (shift ? KeyEvent.META_SHIFT_ON : 0)
                        | (control ? KeyEvent.META_CTRL_ON : 0)
                        | (alt ? KeyEvent.META_ALT_ON : 0)
                        | (meta ? KeyEvent.META_META_ON : 0);

        if ((keyEventTypes & KEY_EVENT_TYPE_KEY_PRESS) != 0) {
            if (!activity.dispatchKeyEvent(
                    new KeyEvent(
                            downTime,
                            /* eventTime= */ downTime,
                            KeyEvent.ACTION_DOWN,
                            code,
                            /* repeat= */ 0,
                            metaState))) {
                return false;
            }
        }

        if ((keyEventTypes & KEY_EVENT_TYPE_KEY_RELEASE) != 0) {
            if (!activity.dispatchKeyEvent(
                    new KeyEvent(
                            downTime,
                            /* eventTime= */ System.currentTimeMillis(),
                            KeyEvent.ACTION_UP,
                            code,
                            /* repeat= */ 0,
                            metaState))) {
                return false;
            }
        }

        return true;
    }

    @CalledByNative
    private @Nullable JniPtr<NativeModalDialogManagerBridge> getNativeModalDialogManagerBridge() {
        ModalDialogManager manager = getModalDialogManager();
        if (manager == null) {
            return null;
        }
        return manager.getOrCreateNativeBridge();
    }

    @CalledByNative
    private void showToast(@JniType("std::string") String text) {
        Context context = getContext().get();
        if (context != null) {
            Toast.makeText(context, text, Toast.LENGTH_SHORT).show();
        }
    }

    /**
     * @return Whether this instance is destroyed.
     */
    public boolean isDestroyed() {
        return mDestroyStack != null;
    }

    /**
     * @return Null if not destroyed, or the exception containing the stack of the destroy call.
     */
    public @Nullable RuntimeException getDestroyStack() {
        return mDestroyStack;
    }

    @CalledByNative
    @Override
    public void destroy() {
        if (mInsetObserver != null && mWindowInsetObserver != null) {
            mInsetObserver.removeObserver(mWindowInsetObserver);
        }
        long now = SystemClock.uptimeMillis();
        // This is safe to call even if the window was not occluded before destruction.
        updateMetricsOnUnoccluded();
        if (mWindowAndroidOcclusionMetrics != null) {
            mWindowAndroidOcclusionMetrics.onDestroy();
        }

        long lifetimeMs = now - mCreationTimeMs;
        if (lifetimeMs > 0 && mIsOcclusionTracked) {
            int percent = Math.round(mTotalOccludedTimeMs * 100f / lifetimeMs);
            // TODO(crbug.com/488882847): Rename to non-experimental once occlusion experiments are
            // complete.
            RecordHistogram.recordPercentageHistogram(
                    "Android.Window.OcclusionExperimental.OccludedTimePercent", percent);
        }

        LifetimeAssert.destroy(mLifetimeAssert);
        if (mDestroyStack == null) {
            mDestroyStack = new RuntimeException("WindowAndroid.destroy");
        }
        mDisplayAndroid.removeObserver(this);

        Context context = mContextRef.get();
        if (context != null && mComponentCallbacks != null) {
            try {
                context.unregisterComponentCallbacks(mComponentCallbacks);
            } catch (IllegalStateException e) {
                // If unregistering gets skipped, it's probably a real leak, but it's an app
                // embedding
                // WebView doing something sketchy with the context (e.g. detaching the base
                // context),
                // so it's not like there's anything better we can do here.
                Log.w(TAG, "Failed to unregister ComponentCallbacks", e);
            }
            mComponentCallbacks = null;
        }

        // Destroys the c++ WindowAndroid object if one has been created.
        if (mNativeWindowAndroid != 0) {
            // Native code clears |mNativeWindowAndroid|.
            WindowAndroidJni.get().destroy(mNativeWindowAndroid);
        }

        mUnownedUserDataHost.destroy();
        mApplicationBottomInsetSupplier.destroy();

        if (mKeyboardVisibilityDelegate != null
                && KeyboardVisibilityDelegate.getInstance() == mKeyboardVisibilityDelegate) {
            KeyboardVisibilityDelegate.setInstance(new KeyboardVisibilityDelegate() {});
        }

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S_V2) {
            if (mOverlayTransformApiHelper != null) {
                mOverlayTransformApiHelper.destroy();
            }
        }

        if (mOcclusionTrackingAllowed) {
            View decorView = getDecorView();
            if (decorView != null) {
                decorView.removeOnAttachStateChangeListener(this);
            }
        }

        removePointerLockViews();
    }

    /**
     * Returns a pointer to the c++ AndroidWindow object and calls the initializer if
     * the object has not been previously initialized.
     * @return A pointer to the c++ AndroidWindow.
     */
    @CalledByNative
    private long getNativePointer() {
        if (mNativeWindowAndroid == 0) {
            mNativeWindowAndroid =
                    WindowAndroidJni.get()
                            .init(
                                    this,
                                    mDisplayAndroid.getDisplayId(),
                                    getMouseWheelScrollFactor(),
                                    getWindowIsWideColorGamut());
            onAdaptiveRefreshRateInfoChanged(mDisplayAndroid.getAdaptiveRefreshRateInfo());
        }
        return mNativeWindowAndroid;
    }

    /* package */ void setNativePointerForTesting(long ptr) {
        mNativeWindowAndroid = ptr;
    }

    /**
     * Returns current wheel scroll factor (physical pixels per mouse scroll click).
     *
     * @return wheel scroll factor or zero if attr retrieval fails.
     */
    private float getMouseWheelScrollFactor() {
        TypedValue outValue = new TypedValue();
        Context context = getContext().get();
        if (context != null
                && context.getTheme()
                        .resolveAttribute(android.R.attr.listPreferredItemHeight, outValue, true)) {
            // This is the same attribute used by Android Views to scale wheel
            // event motion into scroll deltas.
            return outValue.getDimension(context.getResources().getDisplayMetrics());
        }
        return 0;
    }

    // Helper to get the android Window. Always null for application context. Need to null check
    // result returning value.

    public @Nullable Window getWindow() {
        Activity activity = ContextUtils.activityFromContext(mContextRef.get());
        if (activity == null || activity.isFinishing()) return null;
        return activity.getWindow();
    }

    // This is android.view.Window.isWideColorGamut, which is only set if the passed in Context is
    // an Activity. This is normally not needed for apps which can decide whether to enable wide
    // gamut (on supported hardware and os). However it is important for embedders like WebView
    // which do not make the wide gamut decision to check this at run time.
    private boolean getWindowIsWideColorGamut() {
        Window window = getWindow();
        if (window == null) return false;
        return window.isWideColorGamut();
    }

    /**
     * Set the animation placeholder view, which we set to 'draw' during animations, such that
     * animations aren't clipped by the SurfaceView 'hole'. This can be the SurfaceView itself or a
     * view directly on top of it. This could be extended to many views if we ever need it.
     */
    public void setAnimationPlaceholderView(View view) {
        mAnimationPlaceholderView = view;
    }

    protected void setKeyboardDelegate(KeyboardVisibilityDelegate keyboardDelegate) {
        mKeyboardVisibilityDelegate = keyboardDelegate;
        // TODO(crbug.com/343936788): Remove - callers should use the window to get the delegate.
        KeyboardVisibilityDelegate.setInstance(keyboardDelegate);
    }

    /**
     * The returned {@link KeyboardVisibilityDelegate} can read and influence the soft keyboard.
     *
     * @return a {@link KeyboardVisibilityDelegate} specific for this window.
     */
    public KeyboardVisibilityDelegate getKeyboardDelegate() {
        return mKeyboardVisibilityDelegate != null
                ? mKeyboardVisibilityDelegate
                : KeyboardVisibilityDelegate.getInstance();
    }

    @CalledByNative
    @VisibleForTesting(otherwise = PRIVATE)
    boolean isSoftKeyboardVisible(View view) {
        return getKeyboardDelegate().isKeyboardVisible(view);
    }

    @CalledByNativeForTesting
    private void setSoftKeyboardVisibleForTesting(boolean visible) {
        KeyboardVisibilityDelegate oldDelegate = mKeyboardVisibilityDelegate;
        // Assign directly instead of calling `setKeyboardDelegate()` to avoid
        // mutating the process-wide `KeyboardVisibilityDelegate` singleton.
        mKeyboardVisibilityDelegate =
                new KeyboardVisibilityDelegate() {
                    @Override
                    public boolean isKeyboardVisible(View view) {
                        return visible;
                    }
                };
        ResettersForTesting.register(() -> mKeyboardVisibilityDelegate = oldDelegate);
    }

    /**
     * @param delegate The delegate to handle keyboard events.
     */
    public void setKeyboardShortcutsDelegate(KeyboardShortcutsDelegate delegate) {
        mKeyboardShortcutsDelegate = delegate;
    }

    /**
     * @return The delegate to handle keyboard events.
     */
    public @Nullable KeyboardShortcutsDelegate getKeyboardShortcutsDelegate() {
        return mKeyboardShortcutsDelegate;
    }

    /** Returns the {@link InsetObserver} for the root view of the activity or null. */
    public @Nullable InsetObserver getInsetObserver() {
        return mInsetObserver;
    }

    /**
     * @return A mechanism for updating and observing the bottom inset of the browser window.
     */
    public ApplicationViewportInsetTracker getApplicationBottomInsetTracker() {
        return mApplicationBottomInsetSupplier;
    }

    /**
     * Start a post-layout animation on top of web content.
     *
     * By default, Android optimizes what it shows on top of SurfaceViews (saves power).
     * Effectively, layouts determine what gets drawn and post-layout animations outside
     * of this area may be 'clipped'. Using this method to start such animations will
     * ensure that nothing is clipped during the animation, and restore the optimal
     * state when the animation ends.
     */
    public void startAnimationOverContent(Animator animation) {
        // We may not need an animation placeholder (eg. Webview doesn't use SurfaceView)
        if (mAnimationPlaceholderView == null) return;
        if (animation.isStarted()) throw new IllegalArgumentException("Already started.");
        boolean added = mAnimationsOverContent.add(animation);
        if (!added) throw new IllegalArgumentException("Already Added.");

        // We start the animation in this method to help guarantee that we never get stuck in this
        // state or leak objects into the set. Starting the animation here should guarantee that we
        // get an onAnimationEnd callback, and remove this animation.
        animation.start();

        // When the first animation starts, make the placeholder 'draw' itself.
        if (mAnimationPlaceholderView.willNotDraw()) {
            mAnimationPlaceholderView.setWillNotDraw(false);
        }

        // When the last animation ends, remove the placeholder view,
        // returning to the default optimized state.
        animation.addListener(
                new AnimatorListenerAdapter() {
                    @Override
                    public void onAnimationEnd(Animator animation) {
                        animation.removeListener(this);
                        mAnimationsOverContent.remove(animation);
                        if (mAnimationsOverContent.isEmpty()) {
                            assumeNonNull(mAnimationPlaceholderView).setWillNotDraw(true);
                        }
                    }
                });
    }

    /**
     * Getter for the current context (not necessarily the application context).
     * Make no assumptions regarding what type of Context is returned here, it could be for example
     * an Activity or a Context created specifically to target an external display.
     * The returned WeakReference is immutable and calling clear will throw an exception.
     */
    public WeakReference<Context> getContext() {
        return mContextRef;
    }

    /**
     * Returns the raw Context object. This is a helper for native code to directly access the
     * unwrapped Context instead of dealing with the WeakReference returned by getContext().
     *
     * @return The Context associated with this WindowAndroid, or null if it's been garbage
     *     collected.
     */
    @CalledByNative
    private @Nullable Context getContextForNative() {
        return mContextRef.get();
    }

    /** Return the decor view, or null. */
    private @Nullable View getDecorView() {
        Window window = getWindow();
        if (window == null) return null;
        return window.getDecorView();
    }

    /** Return the current window token, or null. */
    public @Nullable IBinder getWindowToken() {
        Window window = getWindow();
        if (window == null) return null;
        View decorView = window.peekDecorView();
        if (decorView == null) return null;
        return decorView.getWindowToken();
    }

    /**
     * As long as there are still animations which haven't ended, this will return false.
     * @return True if all known animations have ended.
     */
    @VisibleForTesting
    public boolean haveAnimationsEnded() {
        return mAnimationsOverContent.isEmpty();
    }

    @Override
    public void onRefreshRateChanged(float refreshRate) {
        if (mNativeWindowAndroid != 0) {
            WindowAndroidJni.get().onUpdateRefreshRate(mNativeWindowAndroid, refreshRate);
        }
    }

    protected void onWindowFocusChanged(boolean hasFocus) {
        mHasFocus = hasFocus;
        if (!mHasFocus) {
            // `preferredDisplayModeId` affects other windows even when this window is not in focus,
            // so reset to no preference when not in focus.
            doSetPreferredRefreshRate(0);
        } else {
            doSetPreferredRefreshRate(mRefreshRate);
        }
    }

    @Override
    public void onCurrentModeChanged(Display.@Nullable Mode currentMode) {
        recomputeSupportedRefreshRates();
    }

    @Override
    public void onDisplayModesChanged(@Nullable List<Display.Mode> supportedModes) {
        recomputeSupportedRefreshRates();
    }

    /** Refreshes the display associated with this window. */
    private void updateDisplayForContext() {
        Context context = mContextRef.get();
        if (context == null) return;
        DisplayAndroid newDisplay = DisplayAndroid.getNonMultiDisplay(context);
        if (newDisplay != mDisplayAndroid) {
            if (UiAndroidFeatureList.sConnectedDisplayDensityDebugLogs.isEnabled()) {
                Log.i(
                        TAG,
                        "updateDisplayForContext: displayId=%d->%d, dipScale=%.2f->%.2f",
                        mDisplayAndroid.getDisplayId(),
                        newDisplay.getDisplayId(),
                        mDisplayAndroid.getDipScale(),
                        newDisplay.getDipScale());
            }
            mDisplayAndroid.removeObserver(this);
            mDisplayAndroid = newDisplay;
            mDisplayAndroid.addObserver(this);
            if (mNativeWindowAndroid != 0) {
                WindowAndroidJni.get()
                        .onUpdateDisplayId(mNativeWindowAndroid, mDisplayAndroid.getDisplayId());
                onAdaptiveRefreshRateInfoChanged(mDisplayAndroid.getAdaptiveRefreshRateInfo());
                onRefreshRateChanged(mDisplayAndroid.getRefreshRate());
            }
            mAllowChangeRefreshRate = computeAllowChangeRefreshRate(context);
            if (!mAllowChangeRefreshRate) {
                doSetPreferredRefreshRate(0);
            }
            recomputeSupportedRefreshRates();
        }
    }

    @Override
    public void onAdaptiveRefreshRateInfoChanged(DisplayAndroid.AdaptiveRefreshRateInfo arrInfo) {
        if (mNativeWindowAndroid == 0) return;
        List<FrameRateVelocityPoint> velocityMapping = arrInfo.velocityMapping;
        int velocityArraySize = velocityMapping == null ? 0 : velocityMapping.size();
        float[] framePerSecondArray = new float[velocityArraySize];
        float[] dpPerSecondArray = new float[velocityArraySize];

        // getFramePerSecond() added in CINNAMON_BUN. Check needed for Android Lint.
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.CINNAMON_BUN && velocityMapping != null) {
            for (int i = 0; i < velocityArraySize; ++i) {
                FrameRateVelocityPoint point = velocityMapping.get(i);
                framePerSecondArray[i] = point.getFramePerSecond();
                dpPerSecondArray[i] = point.getDpPerSecond();
            }
        }
        WindowAndroidJni.get()
                .onAdaptiveRefreshRateInfoChanged(
                        mNativeWindowAndroid,
                        arrInfo.supportsAdaptiveRefreshRate,
                        arrInfo.suggestedFrameRateHigh,
                        framePerSecondArray,
                        dpPerSecondArray);
    }

    @CalledByNative
    public void setWideColorEnabled(boolean enabled) {
        Window window = getWindow();
        if (window == null) return;

        int colorMode =
                enabled
                        ? ActivityInfo.COLOR_MODE_WIDE_COLOR_GAMUT
                        : ActivityInfo.COLOR_MODE_DEFAULT;
        window.setColorMode(colorMode);
    }

    private void recomputeSupportedRefreshRates() {
        Display.Mode currentMode = mDisplayAndroid.getCurrentMode();
        List<Display.Mode> supportedModes = mDisplayAndroid.getSupportedModes();
        // Note: getCurrentMode() and getSupportedModes() can return null in some situations - see
        // crbug.com/1401514.
        if (currentMode == null || supportedModes == null || supportedModes.size() == 0) {
            return;
        }

        List<Display.Mode> supportedRefreshRateModes = new ArrayList<Display.Mode>();
        for (int i = 0; i < supportedModes.size(); ++i) {
            if (currentMode.equals(supportedModes.get(i))) {
                supportedRefreshRateModes.add(supportedModes.get(i));
                continue;
            }

            // Only advertise refresh rates which wouldn't change other configurations on the
            // Display.
            if (currentMode.getPhysicalWidth() == supportedModes.get(i).getPhysicalWidth()
                    && currentMode.getPhysicalHeight() == supportedModes.get(i).getPhysicalHeight()
                    && currentMode.getRefreshRate() != supportedModes.get(i).getRefreshRate()) {
                supportedRefreshRateModes.add(supportedModes.get(i));
            }
        }

        boolean changed = !supportedRefreshRateModes.equals(mSupportedRefreshRateModes);
        if (changed) {
            mSupportedRefreshRateModes = supportedRefreshRateModes;
            if (mNativeWindowAndroid != 0) {
                WindowAndroidJni.get()
                        .onSupportedRefreshRatesUpdated(
                                mNativeWindowAndroid, getSupportedRefreshRates());
            }
        }
    }

    @CalledByNative
    private float getRefreshRate() {
        return mDisplayAndroid.getRefreshRate();
    }

    @SuppressLint("NewApi")
    // mSupportedRefreshRateModes should only be set if Display.Mode is available.
    @CalledByNative
    private float @Nullable [] getSupportedRefreshRates() {
        if (mSupportedRefreshRateModes == null || !mAllowChangeRefreshRate) return null;

        float[] supportedRefreshRates = new float[mSupportedRefreshRateModes.size()];
        for (int i = 0; i < mSupportedRefreshRateModes.size(); ++i) {
            supportedRefreshRates[i] = mSupportedRefreshRateModes.get(i).getRefreshRate();
        }
        return supportedRefreshRates;
    }

    @SuppressLint("NewApi")
    @CalledByNative
    /* package */ void setPreferredRefreshRate(float preferredRefreshRate) {
        mRefreshRate = preferredRefreshRate;
        if (mHasFocus) doSetPreferredRefreshRate(preferredRefreshRate);
    }

    private void doSetPreferredRefreshRate(float preferredRefreshRate) {
        if (!mAllowChangeRefreshRate && preferredRefreshRate != 0) return;

        int preferredModeId = getPreferredModeId(preferredRefreshRate);
        Window window = getWindow();
        if (window == null) return;
        WindowManager.LayoutParams params = window.getAttributes();
        if (params.preferredDisplayModeId == preferredModeId) return;

        params.preferredDisplayModeId = preferredModeId;
        window.setAttributes(params);
    }

    @SuppressLint("NewApi")
    // mSupportedRefreshRateModes should only be set if Display.Mode is available.
    private int getPreferredModeId(float preferredRefreshRate) {
        if (preferredRefreshRate == 0 || mSupportedRefreshRateModes == null) return 0;

        Display.Mode preferredMode = null;
        float preferredModeDelta = Float.MAX_VALUE;

        for (int i = 0; i < mSupportedRefreshRateModes.size(); ++i) {
            Display.Mode mode = mSupportedRefreshRateModes.get(i);
            float delta = Math.abs(preferredRefreshRate - mode.getRefreshRate());
            if (delta < preferredModeDelta) {
                preferredModeDelta = delta;
                preferredMode = mode;
            }
        }

        if (preferredMode == null || preferredModeDelta > MAX_REFRESH_RATE_DELTA) {
            Log.e(TAG, "Refresh rate not supported : " + preferredRefreshRate);
            return 0;
        }

        return preferredMode.getModeId();
    }

    /**
     * @return The {@link UnownedUserDataHost} attached to the current {@link WindowAndroid}.
     */
    public UnownedUserDataHost getUnownedUserDataHost() {
        return mUnownedUserDataHost;
    }

    void onOverlayTransformUpdated() {
        if (mNativeWindowAndroid != 0) {
            WindowAndroidJni.get().onOverlayTransformUpdated(mNativeWindowAndroid);
        }
    }

    @CalledByNative
    private @OverlayTransform int getOverlayTransform() {
        int overlayTransform = OverlayTransform.INVALID;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S_V2
                && mOverlayTransformApiHelper != null) {
            overlayTransform = mOverlayTransformApiHelper.getOverlayTransform();
        }
        // Fallback to display rotation
        if (overlayTransform == OverlayTransform.INVALID) {
            switch (mDisplayAndroid.getRotation()) {
                case Surface.ROTATION_0:
                    return OverlayTransform.NONE;
                case Surface.ROTATION_90:
                    return OverlayTransform.ROTATE_CLOCKWISE_90;
                case Surface.ROTATION_180:
                    return OverlayTransform.ROTATE_CLOCKWISE_180;
                case Surface.ROTATION_270:
                    return OverlayTransform.ROTATE_CLOCKWISE_270;
                default:
                    return OverlayTransform.NONE;
            }
        }
        return overlayTransform;
    }

    public void setUnfoldLatencyBeginTime(long beginTimestampMs) {
        try (TraceEvent e = TraceEvent.scoped("setUnfoldLatencyBeginTime")) {
            if (mNativeWindowAndroid != 0) {
                WindowAndroidJni.get()
                        .sendUnfoldLatencyBeginTimestamp(mNativeWindowAndroid, beginTimestampMs);
            }
        }
    }

    @CalledByNative
    @VisibleForTesting(otherwise = PRIVATE)
    public boolean requestPointerLock(View view) {
        assert mPointerLockChangeView == null;
        assert mPointerLockingView == null;

        if (!mHasFocus || !view.hasFocus()) {
            return false;
        }

        Context context = assumeNonNull(getContext().get());
        mPointerLockChangeView =
                new View(context) {
                    @Override
                    public void onPointerCaptureChange(boolean hasCapture) {
                        super.onPointerCaptureChange(hasCapture);
                        onPointerLockChangeEvent(hasCapture);
                    }
                };

        var decorView = getDecorView();
        if (decorView instanceof ViewGroup decorViewGroup) {
            decorViewGroup.addView(mPointerLockChangeView);
        }

        mPointerLockingViewFocusChangeListener =
                (view2, hasFocus) -> onPointerLockingViewFocusChange(hasFocus);
        mPointerLockingViewPrvFocusChangeListener = view.getOnFocusChangeListener();

        view.setOnFocusChangeListener(mPointerLockingViewFocusChangeListener);

        // Pointer lock API equivalent on Android is called pointer capture
        view.requestPointerCapture();
        mPointerLockingView = view;
        return true;
    }

    @CalledByNative
    @VisibleForTesting(otherwise = PRIVATE)
    public void releasePointerLock(View view) {
        releasePointerLockHelper(view, true, false);
    }

    private void onPointerLockChangeEvent(boolean hasLock) {
        assert mPointerLockingView != null;

        if (!hasLock) {
            releasePointerLockHelper(mPointerLockingView, false, true);
        }
    }

    private void onPointerLockingViewFocusChange(boolean hasFocus) {
        assert mPointerLockingView != null;

        if (mPointerLockingViewPrvFocusChangeListener != null) {
            mPointerLockingViewPrvFocusChangeListener.onFocusChange(mPointerLockingView, hasFocus);
        }

        if (!hasFocus) {
            releasePointerLockHelper(mPointerLockingView, true, true);
        }
    }

    private void releasePointerLockHelper(
            View view, boolean callReleasePointerForView, boolean callbackNativeWindow) {
        assert mPointerLockingView != null;
        assert view == mPointerLockingView;

        if (callReleasePointerForView) {
            mPointerLockingView.releasePointerCapture();
        }
        if (callbackNativeWindow && mNativeWindowAndroid != 0) {
            WindowAndroidJni.get().onWindowPointerLockRelease(mNativeWindowAndroid);
        }

        removePointerLockViews();
    }

    private void removePointerLockViews() {
        // Remove the view from its actual parent rather than from getDecorView(), which returns
        // null once the activity is finishing. The window can still receive pointer capture
        // changes at that point, which would be delivered to a leaked view after the lock state
        // below has been cleared.
        if (mPointerLockChangeView != null
                && mPointerLockChangeView.getParent() instanceof ViewGroup parent) {
            parent.removeView(mPointerLockChangeView);
        }
        if (mPointerLockingView != null) {
            assert mPointerLockingViewFocusChangeListener != null;

            if (mPointerLockingView.getOnFocusChangeListener()
                    != mPointerLockingViewFocusChangeListener) {
                Log.w(TAG, "Pointer locking view focus listener was changed");
            } else {
                mPointerLockingView.setOnFocusChangeListener(
                        mPointerLockingViewPrvFocusChangeListener);
            }
        }

        mPointerLockChangeView = null;
        mPointerLockingView = null;
        mPointerLockingViewFocusChangeListener = null;
        mPointerLockingViewPrvFocusChangeListener = null;
    }

    @Nullable View getPointerLockChangeViewForTesting() {
        return mPointerLockChangeView;
    }

    View.@Nullable OnFocusChangeListener getPointerLockingViewFocusChangeListenerForTesting() {
        return mPointerLockingViewFocusChangeListener;
    }

    @CalledByNative
    private boolean setHasKeyboardCapture(boolean hasCapture) {
        Window window = getWindow();
        if (window == null) return false;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.BAKLAVA
                && Build.VERSION.SDK_INT_FULL >= Build.VERSION_CODES_FULL.BAKLAVA_1) {
            WindowManager.LayoutParams params = window.getAttributes();
            params.setKeyboardCaptureEnabled(hasCapture);
            window.setAttributes(params);
            return true;
        }
        return false;
    }

    /**
     * Returns bounds of this window in global dp coordinates (takes display topology into account).
     */
    @CalledByNative
    @VisibleForTesting(otherwise = PRIVATE)
    public int @Nullable [] getBoundsInScreenCoordinates() {
        // For older API levels fall through to default behavior.
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) {
            return null;
        }

        final Context context = getContext().get();
        if (context == null) {
            return null;
        }

        final WindowManager wm = context.getSystemService(WindowManager.class);
        final Rect boundsPx = wm.getCurrentWindowMetrics().getBounds();
        final DisplayAndroid display = getDisplay();
        final Rect globalBoundsDp =
                DisplayUtil.convertLocalPxToGlobalDipCoordinates(display, boundsPx);

        return new int[] {
            globalBoundsDp.left, globalBoundsDp.top, globalBoundsDp.width(), globalBoundsDp.height()
        }; // x, y, width, height
    }

    @RequiresApi(Build.VERSION_CODES.R)
    private void maybeSendWindowPositionChangedEventToNative() {
        final long startTimeMs = SystemClock.elapsedRealtime();

        if (mNativeWindowAndroid == 0) {
            return;
        }

        final Context context = mContextRef.get();
        if (context == null) {
            return;
        }

        final WindowManager wm = context.getSystemService(WindowManager.class);
        final Rect boundsPx = wm.getCurrentWindowMetrics().getBounds();
        if (boundsPx.equals(mLastWindowBounds)) {
            return;
        }
        mLastWindowBounds = boundsPx;

        WindowAndroidJni.get().onWindowPositionChanged(mNativeWindowAndroid);

        final long durationMs = SystemClock.elapsedRealtime() - startTimeMs;
        RecordHistogram.recordTimesHistogram("Android.Window.TimeToUpdateWindowBounds", durationMs);
    }

    @NativeMethods
    interface Natives {
        long init(
                WindowAndroid caller,
                int displayId,
                float scrollFactor,
                boolean windowIsWideColorGamut);

        void onVisibilityChanged(long nativeWindowAndroid, boolean visible);

        void onOcclusionChanged(long nativeWindowAndroid, boolean occluded);

        void onActivityStopped(long nativeWindowAndroid);

        void onActivityStarted(long nativeWindowAndroid);

        void onUpdateRefreshRate(long nativeWindowAndroid, float refreshRate);

        void onUpdateDisplayId(long nativeWindowAndroid, int displayId);

        void destroy(long nativeWindowAndroid);

        void onSupportedRefreshRatesUpdated(
                long nativeWindowAndroid, float @Nullable [] supportedRefreshRates);

        void onAdaptiveRefreshRateInfoChanged(
                long nativeWindowAndroid,
                boolean supportsAdaptiveRefreshRate,
                float suggestedFrameRateHigh,
                @JniType("std::vector<jfloat>") float[] framePerSecondArray,
                @JniType("std::vector<jfloat>") float[] dpPerSecondArray);

        void onOverlayTransformUpdated(long nativeWindowAndroid);

        void sendUnfoldLatencyBeginTimestamp(long nativeWindowAndroid, long beginTimestampMs);

        void onWindowPointerLockRelease(long nativeWindowAndroid);

        void onWindowPositionChanged(long nativeWindowAndroid);
    }
}
