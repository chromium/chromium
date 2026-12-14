// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions.omt_prefetch;

import android.os.Build;
import android.view.SurfaceControl;
import android.view.SurfaceView;
import android.view.WindowManager;
import android.window.InputTransferToken;

import androidx.annotation.CheckResult;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.base.ContextUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * Anchor for Off-Main-Thread (OMT) Suggestions Input routing JNI connection.
 *
 * <p>Binds the Java-side SuggestionsOmtOverlayView lifecycle with native AInputReceiver
 * registration. Intercepting ACTION_DOWN on a background thread allows measuring hardware
 * touch-down delay off-main-thread before transferring touch gesture focus back to the main window
 * token via WindowManager.transferTouchGesture().
 */
@NullMarked
@JNINamespace("omnibox")
class SuggestionsOmtInputAnchor {
    @JniType("::omnibox::OmtInputReceiverState")
    interface NativeOmtInputReceiverState extends JniTypeToken {}

    @JniType("::omnibox::ScopedSurfaceControl")
    interface NativeSurfaceControl extends JniTypeToken {}

    /**
     * Transfers active touch gesture from the overlay surface token to the main window token.
     *
     * <p>Invoked from native code on the background input thread upon intercepting ACTION_DOWN.
     *
     * @param fromToken Input transfer token of the source overlay surface.
     * @param toToken Input transfer token of the destination main Chrome window.
     * @param onTouchTransferred Callback invoked when the touch gesture transfer succeeds.
     * @return Whether the touch gesture transfer request succeeded.
     */
    @CalledByNative
    static boolean transferTouch(
            InputTransferToken fromToken, InputTransferToken toToken, Runnable onTouchTransferred) {
        // Gated to Android 16+ (Baklava / API Level 36+) to avoid the AInputReceiver_release()
        // crash bug present in Android 15 (https://crbug.com/368251173).
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.BAKLAVA) {
            WindowManager windowManager =
                    ContextUtils.getApplicationContext().getSystemService(WindowManager.class);
            if (windowManager != null) {
                boolean result = windowManager.transferTouchGesture(fromToken, toToken);
                RecordHistogram.recordBooleanHistogram(
                        "Android.Omnibox.OMTPrefetch.TouchTransferSuccess", result);
                if (result) {
                    onTouchTransferred.run();
                }
                return result;
            }
        }
        return false;
    }

    @NativeMethods
    interface Natives {
        /**
         * Acquires a native {@code ASurfaceControl} strong reference from {@code surfaceControl}.
         *
         * <p>Required calling context: Must be invoked synchronously on the UI thread immediately
         * after verifying {@link SurfaceControl#isValid()} is {@code true} (within {@code
         * SurfaceHolder.Callback#surfaceCreated}). Calling from a background thread or without a
         * same-thread {@code isValid()} check allows {@link SurfaceView} teardown to zero {@code
         * SurfaceControl.mNativeObject}, causing NDK {@code ASurfaceControl_fromJava} to fatally
         * abort ({@code SIGABRT}). The caller must call {@link JniUniquePtr#destroy()} on the
         * returned handle, or the native {@code ASurfaceControl} strong reference leaks and {@code
         * LifetimeAssert} throws on GC/teardown.
         *
         * @param surfaceControl Valid Java {@link SurfaceControl} backing the overlay SurfaceView.
         * @return Owned handle to the native {@code ScopedSurfaceControl}, or {@code null} if
         *     acquisition failed or native input receivers are unsupported.
         */
        @CheckResult
        @Nullable JniUniquePtr<NativeSurfaceControl> acquireSurfaceControl(
                SurfaceControl surfaceControl);

        /**
         * Registers a native AInputReceiver on the background thread's ALooper.
         *
         * <p>Required calling context: Must be invoked on the background {@code HandlerThread}
         * where the target {@code ALooper} is active, passing a live (undestroyed) {@code
         * surfaceControl} handle. Passing an already-destroyed {@code surfaceControl} throws {@link
         * IllegalStateException}; invoking or destroying the returned handle on another thread
         * violates {@code AInputReceiver}'s {@code ALooper} affinity; dropping the returned handle
         * without calling {@link JniUniquePtr#destroy()} leaks the native input channel and trips
         * {@code LifetimeAssert}.
         *
         * @param surfaceControl Acquired native surface control handle for the overlay SurfaceView.
         * @param mainWindowToken Main window input transfer token to pair with the receiver.
         * @param onTouchTransferred Callback invoked when a touch gesture is transferred from the
         *     overlay surface to the main window.
         * @param onHoverDetected Callback invoked when a hover event is intercepted on the overlay
         *     surface.
         * @return Owned handle to the allocated native OmtInputReceiverState instance, or null if
         *     registration failed. Must be destroyed on the same background HandlerThread.
         */
        @CheckResult
        @Nullable JniUniquePtr<NativeOmtInputReceiverState> registerInputReceiver(
                JniPtr<NativeSurfaceControl> surfaceControl,
                InputTransferToken mainWindowToken,
                Runnable onTouchTransferred,
                @JniType("base::RepeatingClosure") Runnable onHoverDetected);
    }
}
