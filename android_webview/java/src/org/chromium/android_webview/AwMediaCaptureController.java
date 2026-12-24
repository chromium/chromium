// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview;

import androidx.annotation.UiThread;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.android_webview.common.Lifetime;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.Executor;
import java.util.function.Supplier;

/**
 * Observes and controls active camera and microphone media capture streams for an {@link
 * AwContents}.
 */
@JNINamespace("android_webview")
@NullMarked
@Lifetime.WebView
public class AwMediaCaptureController {
    @JniType("android_webview::AwMediaCaptureController")
    public interface Native extends JniTypeToken {}

    /** Listener notified when media capture state changes in the WebView. */
    public interface MediaCaptureListener {
        void onMediaCaptureStateChanged(AwMediaCaptureState state);
    }

    private static final class ListenerRegistration {
        final Executor mExecutor;
        final MediaCaptureListener mListener;
        volatile boolean mCancelled;

        ListenerRegistration(Executor executor, MediaCaptureListener listener) {
            mExecutor = executor;
            mListener = listener;
        }

        void dispatch(AwMediaCaptureState state) {
            if (mCancelled) {
                return;
            }
            mExecutor.execute(
                    () -> {
                        if (!mCancelled) {
                            mListener.onMediaCaptureStateChanged(state);
                        }
                    });
        }
    }

    private final Supplier<@Nullable JniRawPtr<Native>> mNativeSupplier;
    private final Map<MediaCaptureListener, ListenerRegistration> mListeners =
            new LinkedHashMap<>();
    private AwMediaCaptureState mCurrentState = AwMediaCaptureState.NONE;
    private boolean mDestroyed;

    public AwMediaCaptureController(Supplier<@Nullable JniRawPtr<Native>> nativeSupplier) {
        mNativeSupplier = nativeSupplier;
    }

    /** Asynchronously stops all active media captures in the WebView. */
    @UiThread
    public void stopMediaCapture() {
        ThreadUtils.assertOnUiThread();
        if (mDestroyed) {
            return;
        }
        JniRawPtr<Native> nativePtr = mNativeSupplier.get();
        if (nativePtr == null) {
            return;
        }
        try {
            AwMediaCaptureControllerJni.get().stopMediaCapture(nativePtr);
        } finally {
            nativePtr.release();
        }
    }

    /**
     * Adds a listener for media capture state changes. If capture is already active, immediately
     * invokes the listener on {@code executor} with the current state.
     *
     * @throws IllegalStateException if {@code listener} has already been added.
     */
    @UiThread
    public void addMediaCaptureListener(Executor executor, MediaCaptureListener listener) {
        ThreadUtils.assertOnUiThread();
        if (mDestroyed) {
            return;
        }
        if (mListeners.containsKey(listener)) {
            throw new IllegalStateException("Listener has already been added.");
        }
        ListenerRegistration registration = new ListenerRegistration(executor, listener);
        mListeners.put(listener, registration);
        if (mCurrentState.getMediaTypes() != AwMediaCaptureState.MEDIA_NONE) {
            registration.dispatch(mCurrentState);
        }
    }

    /**
     * Removes a previously added {@link MediaCaptureListener}. No-op if the listener is not
     * currently registered.
     */
    @UiThread
    public void removeMediaCaptureListener(MediaCaptureListener listener) {
        ThreadUtils.assertOnUiThread();
        ListenerRegistration registration = mListeners.remove(listener);
        if (registration != null) {
            registration.mCancelled = true;
        }
    }

    @UiThread
    void destroy() {
        ThreadUtils.assertOnUiThread();
        if (mDestroyed) {
            return;
        }
        List<ListenerRegistration> registrations = new ArrayList<>(mListeners.values());
        mListeners.clear();
        boolean wasCapturing = mCurrentState.getMediaTypes() != AwMediaCaptureState.MEDIA_NONE;
        mCurrentState = AwMediaCaptureState.NONE;
        mDestroyed = true;

        for (ListenerRegistration registration : registrations) {
            registration.mCancelled = true;
            if (wasCapturing) {
                registration.mExecutor.execute(
                        () ->
                                registration.mListener.onMediaCaptureStateChanged(
                                        AwMediaCaptureState.NONE));
            }
        }
    }

    @CalledByNative
    private void onMediaCaptureStateChanged(
            @JniType("std::string") String pageUrl, @AwMediaCaptureState.MediaType int mediaTypes) {
        ThreadUtils.assertOnUiThread();
        if (mDestroyed) {
            return;
        }
        AwMediaCaptureState newState =
                mediaTypes == AwMediaCaptureState.MEDIA_NONE
                        ? AwMediaCaptureState.NONE
                        : new AwMediaCaptureState(pageUrl, mediaTypes);
        if (newState.equals(mCurrentState)) {
            return;
        }
        mCurrentState = newState;
        if (mListeners.isEmpty()) {
            return;
        }
        for (ListenerRegistration registration : new ArrayList<>(mListeners.values())) {
            registration.dispatch(newState);
        }
    }

    @NativeMethods
    interface Natives {
        void stopMediaCapture(JniPtr<Native> self);
    }
}
