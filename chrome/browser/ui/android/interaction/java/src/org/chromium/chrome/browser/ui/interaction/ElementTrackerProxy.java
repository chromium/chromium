// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.interaction;

import android.graphics.Rect;

import org.jni_zero.CalledByNative;
import org.jni_zero.CalledByNativeForTesting;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.Log;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.ui.interaction.ElementTracker;
import org.chromium.ui.interaction.ElementTrackerListener;
import org.chromium.ui.interaction.TrackedElement;

/** Provides the JNI interface between {@link ElementTracker} and C++ ElementTrackerAndroid. */
@JNINamespace("ui")
@NullMarked
public class ElementTrackerProxy implements ElementTrackerListener {
    private static final String TAG = "ElementTrackerProxy";

    @NativeMethods
    interface Natives {
        void init();

        void onTrackedElementRegistered(
                @JniType("std::string") String nativeId,
                @JniType("std::string") String secondaryId,
                @JniType("intptr_t") long context,
                boolean initiallyVisible);

        void onTrackedElementUnregistered(
                @JniType("std::string") String nativeId,
                @JniType("std::string") String secondaryId);

        void onTrackedElementVisibilityChanged(
                @JniType("std::string") String nativeId,
                @JniType("std::string") String secondaryId,
                boolean visible);

        void onTrackedElementActivated(
                @JniType("std::string") String nativeId,
                @JniType("std::string") String secondaryId);

        void onTrackedElementCustomEvent(
                @JniType("std::string") String nativeId,
                @JniType("std::string") String secondaryId,
                @JniType("std::string") String event);
    }

    /**
     * While there is always an `ElementTracker` (lazily created the first time anyone tries to
     * access it), the proxy is created and registered only when the JNI connection is established.
     * This allows it to get a replay of any elements that may already exist and relay them over to
     * the C++ side. It also means that in purely Java-based tests, a mock proxy can be used instead
     * (as this object is never created).
     */
    private static @MonotonicNonNull ElementTrackerProxy sInstance;

    /**
     * Call on browser startup to establish the connection between Java and C++ trackers.
     *
     * <p>JNI must be ready, or an error will occur.
     */
    public static void maybeInitialize() {
        if (sInstance == null) {
            var newInstance = new ElementTrackerProxy();
            try {
                // This may throw an exception if JNI is not ready.
                ElementTrackerProxyJni.get().init();
                // Don't save the instance unless `init()` succeeded.
                sInstance = newInstance;
            } catch (RuntimeException ex) {
                // Check if this is a specific, expected exception in Java-only tests.
                if (ex.getMessage() == null
                        || !ex.getMessage().contains("Native method not present")
                        || !BuildConfig.IS_ROBOLECTRIC) {
                    throw ex;
                }

                // If there is no JNI available in a Robolectric test, print a warning but otherwise
                // this method becomes a no-op.
                Log.w(
                        TAG,
                        "Ignoring initialization of ElementTrackerProxy in a Robolectric test due"
                            + " to no JNI available. If you expected JNI to be available, ensure"
                            + " that maybeInitialize() is called after JNI startup.");
                return;
            }
        }

        // Make sure the proxy is registered as a listener on the `ElementTracker`.
        ElementTracker tracker = ElementTracker.getInstance();
        if (!tracker.hasElementTrackerListener(sInstance)) {
            tracker.addElementTrackerListener(sInstance);
        }
    }

    @Override
    public void onTrackedElementRegistered(TrackedElement element) {
        assert null != element.getNativeIdentifier();
        ElementTrackerProxyJni.get()
                .onTrackedElementRegistered(
                        element.getNativeIdentifier(),
                        element.getSecondaryIdentifier(),
                        element.getWindowTreeId(),
                        element.isVisible());
    }

    @Override
    public void onTrackedElementUnregistering(TrackedElement element) {
        assert null != element.getNativeIdentifier();
        ElementTrackerProxyJni.get()
                .onTrackedElementUnregistered(
                        element.getNativeIdentifier(), element.getSecondaryIdentifier());
    }

    @Override
    public void onTrackedElementVisibilityChanged(TrackedElement element, boolean visible) {
        assert null != element.getNativeIdentifier();
        ElementTrackerProxyJni.get()
                .onTrackedElementVisibilityChanged(
                        element.getNativeIdentifier(), element.getSecondaryIdentifier(), visible);
    }

    @Override
    public void onTrackedElementActivated(TrackedElement element) {
        assert null != element.getNativeIdentifier();
        ElementTrackerProxyJni.get()
                .onTrackedElementActivated(
                        element.getNativeIdentifier(), element.getSecondaryIdentifier());
    }

    @Override
    public void onTrackedElementCustomEvent(TrackedElement element, String event) {
        assert null != element.getNativeIdentifier();
        ElementTrackerProxyJni.get()
                .onTrackedElementCustomEvent(
                        element.getNativeIdentifier(), element.getSecondaryIdentifier(), event);
    }

    @CalledByNative
    public static @JniType("gfx::Rect") Rect getElementBoundsInScreen(
            @JniType("std::string") String nativeId,
            @JniType("std::string_view") String secondaryId) {
        return ElementTracker.getInstance().getElementBoundsInScreen(nativeId, secondaryId);
    }

    @CalledByNativeForTesting
    public static void setForceElementVisibilityForTesting(
            @JniType("std::string") String nativeId, boolean forceVisible) {
        ElementTracker.getInstance()
                .setForceElementVisibilityForTesting( // IN-TEST
                        nativeId, forceVisible);
    }

    @CalledByNativeForTesting
    public static boolean clickElementForTesting(
            @JniType("std::string") String nativeId,
            @JniType("std::string_view") String secondaryId) {
        return ElementTracker.getInstance()
                .clickElementForTesting( // IN-TEST
                        nativeId, secondaryId);
    }
}
