// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content_public.browser.media.capture;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.ComponentCallbacks;
import android.content.Context;
import android.content.res.Configuration;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.media.Image.Plane;
import android.media.projection.MediaProjection;
import android.media.projection.MediaProjectionManager;
import android.os.Build;
import android.os.ConditionVariable;
import android.os.Handler;
import android.os.Looper;
import android.view.WindowManager;

import androidx.activity.result.ActivityResult;
import androidx.annotation.RequiresApi;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.ui.base.WindowAndroid;

import java.lang.ref.WeakReference;
import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.Objects;
import java.util.concurrent.atomic.AtomicReference;

// TODO(crbug.com/535810801): Refactor ScreenCapture to handle thread concurrency more
// cleanly (e.g. by delegating state management to a thread-safe inner class).
/** See comments on `DesktopCapturerAndroid`. */
@NullMarked
@JNINamespace("content")
public class ScreenCapture implements ImageHandler.Delegate {
    private static final String TAG = "ScreenCapture";

    private static class PickState {
        // WeakReference avoids leaking a destroyed WebContents if a capture request is rejected
        // or cancelled after onPick() and before startCapture() consumes this state.
        final WeakReference<WebContents> mWebContents;
        final ActivityResult mActivityResult;

        PickState(WebContents webContents, ActivityResult activityResult) {
            mWebContents = new WeakReference<>(webContents);
            mActivityResult = activityResult;
        }
    }

    /** Holds the state required for screen capture. */
    static class CaptureState {
        public final int width;
        public final int height;
        public final int dpi;
        public final int format;

        CaptureState(int width, int height, int dpi, int format) {
            this.width = width;
            this.height = height;
            this.dpi = dpi;
            this.format = format;
        }

        @Override
        public boolean equals(Object o) {
            if (this == o) return true;
            if (o instanceof CaptureState that) {
                return width == that.width
                        && height == that.height
                        && dpi == that.dpi
                        && format == that.format;
            }
            return false;
        }

        @Override
        public int hashCode() {
            return Objects.hash(width, height, dpi, format);
        }
    }

    @VisibleForTesting
    interface ImageHandlerFactory {
        ImageHandler create(
                CaptureState captureState, ImageHandler.Delegate delegate, Handler handler);
    }

    // Starting a MediaProjection session involves plumbing the results from the content picker,
    // which is done via ActivityResult. This class does not handle how that is achieved, but
    // requires this state to begin the session.
    private static final AtomicReference<@Nullable PickState> sNextPickState =
            new AtomicReference<>();

    // Starting a MediaProjection session requires a foreground service to be running. This class
    // does not handle how that is achieved, but `sLatch` provides a way for this class to wait
    // until that foreground service is running.
    private static final ConditionVariable sLatch = new ConditionVariable(false);

    @JniType("::content::DesktopCapturerAndroid")
    interface NativeDesktopCapturerAndroid extends JniTypeToken {}

    // Holds the pointer to the C++ side object. The C++ side has the ownership of the Java side.
    private volatile @Nullable JniRawPtr<NativeDesktopCapturerAndroid>
            mNativeDesktopCapturerAndroid;

    private final Handler mHandler;
    private final ImageHandlerFactory mImageHandlerFactory;

    private @Nullable MediaProjection mMediaProjection;

    private @Nullable VirtualDisplay mVirtualDisplay;

    // We need to store multiple ImageHandlers here because the native side may still be using
    // Images from the previous ImageHandler when we do a resize. Once all the Images are no longer
    // in use (the release callback is called), then we can close the ImageHandler.
    private final ArrayList<ImageHandler> mImageHandlerQueue = new ArrayList<>();

    private @Nullable WebContents mWebContents;
    private volatile @Nullable WebContentsObserver mWebContentsObserver;
    private volatile @Nullable Context mContext;
    private volatile @Nullable ComponentCallbacks mComponentCallbacks;

    private ScreenCapture(JniRawPtr<NativeDesktopCapturerAndroid> nativeDesktopCapturerAndroid) {
        this(nativeDesktopCapturerAndroid, ImageHandler::new);
    }

    @VisibleForTesting
    ScreenCapture(
            JniRawPtr<NativeDesktopCapturerAndroid> nativeDesktopCapturerAndroid,
            ImageHandlerFactory imageHandlerFactory) {
        mNativeDesktopCapturerAndroid = nativeDesktopCapturerAndroid;
        mHandler = new Handler(assumeNonNull(Looper.myLooper()));
        mImageHandlerFactory = imageHandlerFactory;
    }

    public static void onForegroundServiceRunning(boolean running) {
        if (running) {
            sLatch.open();
        } else {
            sLatch.close();
        }
    }

    /** Blocks until the foreground service is running. */
    public static void waitForegroundServiceRunning() {
        sLatch.block();
    }

    /**
     * Called before attempting to start a ScreenCapture session.
     *
     * <p>The {@link ActivityResult} is consumed by a subsequent call to {@link #startCapture()}. If
     * a previous {@link PickState} was not consumed (for example, because an earlier capture
     * request was rejected or cancelled asynchronously before {@link #startCapture()} ran), this
     * overwrites the stale state.
     *
     * @param webContents The {@link WebContents} initiating the capture.
     * @param activityResult The {@link ActivityResult} from the MediaProjection API.
     */
    public static void onPick(WebContents webContents, ActivityResult activityResult) {
        sNextPickState.set(new PickState(webContents, activityResult));
    }

    public static void resetStaticStateForTesting() {
        sLatch.close();
        sNextPickState.set(null);
    }

    /**
     * Gets the `Context` for the `Activity` the given `WebContents` is associated with.
     *
     * <p>Must be called on the UI thread.
     */
    private static @Nullable Context maybeGetContext(@Nullable WebContents webContents) {
        ThreadUtils.assertOnUiThread();
        if (webContents == null || webContents.isDestroyed()) return null;
        final WindowAndroid window = webContents.getTopLevelNativeWindow();
        if (window == null) return null;
        return window.getContext().get();
    }

    @CalledByNative
    static ScreenCapture create(
            JniRawPtr<NativeDesktopCapturerAndroid> nativeDesktopCapturerAndroid) {
        return new ScreenCapture(nativeDesktopCapturerAndroid);
    }

    /**
     * Starts the screen capture session.
     *
     * <p>This method is called from native C++ code via JNI and runs on the <b>Desktop Capture
     * Thread</b> (background thread).
     *
     * <p>It blocks the capture thread waiting for the foreground service to start. Once running, it
     * executes a blocking call on the <b>UI Thread</b> to safely resolve the Activity context from
     * the WebContents, register lifecycle observers, and return a thread-safe context snapshot to
     * the capture thread.
     *
     * <p>The rest of the initialization (retrieving the MediaProjection service and allocating the
     * VirtualDisplay) is completed on the capture thread.
     *
     * @return true if the capture session was started successfully, false otherwise.
     */
    @RequiresApi(Build.VERSION_CODES.R)
    @CalledByNative
    boolean startCapture() {
        final PickState pickState = sNextPickState.getAndSet(null);
        assert pickState != null;

        final ActivityResult activityResult = pickState.mActivityResult;
        assert activityResult.getData() != null;

        // Fail fast before blocking on the foreground service if the WebContents was already GC'd.
        if (pickState.mWebContents.get() == null) return false;

        // We need to wait for the foreground service to start before trying to use the
        // MediaProjection API. It's okay to block here since we are on the desktop capturer thread.
        sLatch.block();
        if (mNativeDesktopCapturerAndroid == null) return false;

        final WebContents webContents = pickState.mWebContents.get();
        if (webContents == null) return false;
        // Store a local reference to context. This avoids issues such as context becoming null
        // if destroy() is called concurrently. This is safe because the reference is only used
        // on the capture thread.
        final var resolvedContextRef = new AtomicReference<Context>();
        if (!ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (mNativeDesktopCapturerAndroid == null) {
                        return false;
                    }
                    Context context = maybeGetContext(webContents);
                    if (context == null) {
                        return false;
                    }
                    mWebContents = webContents;
                    mContext = context;
                    resolvedContextRef.set(context);
                    mWebContentsObserver =
                            new WebContentsObserver(mWebContents) {
                                @Override
                                public void onTopLevelNativeWindowChanged(
                                        @Nullable WindowAndroid windowAndroid) {
                                    updateContext();
                                }
                            };
                    if (mNativeDesktopCapturerAndroid == null) {
                        return false;
                    }
                    registerComponentCallbacks();
                    return true;
                })) {
            return false;
        }
        if (mNativeDesktopCapturerAndroid == null) return false;

        Context localContext = resolvedContextRef.get();
        final var manager =
                (MediaProjectionManager)
                        localContext.getSystemService(Context.MEDIA_PROJECTION_SERVICE);
        if (manager == null) {
            cleanupJavaResources();
            return false;
        }

        mMediaProjection =
                manager.getMediaProjection(
                        activityResult.getResultCode(), activityResult.getData());
        if (mMediaProjection == null) {
            cleanupJavaResources();
            return false;
        }

        mMediaProjection.registerCallback(new MediaProjectionCallback(), mHandler);

        final var windowManager =
                (WindowManager) localContext.getSystemService(Context.WINDOW_SERVICE);
        final var windowMetrics = windowManager.getMaximumWindowMetrics();
        final Rect bounds = windowMetrics.getBounds();

        createListener(
                new CaptureState(
                        bounds.width(),
                        bounds.height(),
                        localContext.getResources().getConfiguration().densityDpi,
                        PixelFormat.RGBA_8888));

        // If capture already destroyed, then ensure we clean-up.
        if (mNativeDesktopCapturerAndroid == null) {
            cleanupOSResources();
            cleanupJavaResources();
            return false;
        }

        return true;
    }

    @CalledByNative
    void destroy() {
        final var nativePtr = mNativeDesktopCapturerAndroid;
        if (nativePtr != null) {
            mNativeDesktopCapturerAndroid = null;
            nativePtr.release();
        }
        cleanupOSResources();
        cleanupJavaResources();
    }

    private void cleanupOSResources() {
        if (mVirtualDisplay != null) {
            mVirtualDisplay.release();
            mVirtualDisplay = null;
        }
        if (mMediaProjection != null) {
            mMediaProjection.stop();
            mMediaProjection = null;
        }
        // Iterate backwards since closeNow() will cause the `ImageHandler` to be removed from
        // the queue.
        for (int i = mImageHandlerQueue.size() - 1; i >= 0; i--) {
            // Note that we can only immediately close the ImageHandler if we are guaranteed the
            // native side will not try to access Images from it again. We are guaranteed this
            // here since the native side is being destroyed.
            mImageHandlerQueue.get(i).closeNow();
        }
        assert mImageHandlerQueue.isEmpty();
        mImageHandlerQueue.clear();
    }

    private void cleanupJavaResources() {
        ThreadUtils.runOnUiThread(
                () -> {
                    unregisterComponentCallbacks();
                    mContext = null;
                    mWebContents = null;
                    if (mWebContentsObserver != null) {
                        mWebContentsObserver.observe(null);
                        mWebContentsObserver = null;
                    }
                });
    }

    private void updateContext() {
        ThreadUtils.assertOnUiThread();
        unregisterComponentCallbacks();

        mContext = maybeGetContext(mWebContents);
        if (mContext != null) {
            registerComponentCallbacks();
            final Configuration config = mContext.getResources().getConfiguration();
            mHandler.post(() -> onConfigurationChanged(config));
        }
    }

    private void onConfigurationChanged(Configuration config) {
        assert mHandler.getLooper().isCurrentThread();
        if (mNativeDesktopCapturerAndroid == null) return;
        if (mImageHandlerQueue.isEmpty()) return;

        final CaptureState captureState =
                mImageHandlerQueue.get(mImageHandlerQueue.size() - 1).getCaptureState();
        recreateListener(
                new CaptureState(
                        captureState.width,
                        captureState.height,
                        config.densityDpi,
                        captureState.format));
    }

    private void registerComponentCallbacks() {
        ThreadUtils.assertOnUiThread();
        assert mContext != null;
        mComponentCallbacks =
                new ComponentCallbacks() {
                    @Override
                    public void onConfigurationChanged(Configuration newConfig) {
                        mHandler.post(() -> ScreenCapture.this.onConfigurationChanged(newConfig));
                    }

                    @Override
                    public void onLowMemory() {}
                };
        mContext.registerComponentCallbacks(mComponentCallbacks);
    }

    private void unregisterComponentCallbacks() {
        ThreadUtils.assertOnUiThread();
        if (mComponentCallbacks != null) {
            assert mContext != null;
            mContext.unregisterComponentCallbacks(mComponentCallbacks);
            mComponentCallbacks = null;
        }
    }

    private class MediaProjectionCallback extends MediaProjection.Callback {
        @Override
        public void onCapturedContentResize(int width, int height) {
            if (mNativeDesktopCapturerAndroid == null) return;
            if (mContext == null) return;

            final int format =
                    mImageHandlerQueue.get(mImageHandlerQueue.size() - 1).getCaptureState().format;
            recreateListener(
                    new CaptureState(
                            width,
                            height,
                            mContext.getResources().getConfiguration().densityDpi,
                            format));
        }

        @Override
        public void onCapturedContentVisibilityChanged(boolean isVisible) {
            // If the captured content is not visible we don't do anything special.
        }

        @Override
        public void onStop() {
            final var nativePtr = mNativeDesktopCapturerAndroid;
            if (nativePtr == null) return;
            mMediaProjection = null;
            ScreenCaptureJni.get().onStop(nativePtr);
        }
    }

    private ImageHandler createImageHandler(CaptureState captureState) {
        final var imageHandler = mImageHandlerFactory.create(captureState, this, mHandler);
        mImageHandlerQueue.add(imageHandler);
        return imageHandler;
    }

    private void closeImageHandlersBefore(ImageHandler imageHandler) {
        final int idx = mImageHandlerQueue.indexOf(imageHandler);
        assert idx != -1;
        // Iterate backwards since `close` can cause `ImageHandler` to be removed from the queue.
        for (int i = idx - 1; i >= 0; i--) {
            mImageHandlerQueue.get(i).close();
        }
    }

    private void recreateListener(CaptureState captureState) {
        assert !mImageHandlerQueue.isEmpty();
        // Don't recreate if the state hasn't changed.
        if (mImageHandlerQueue
                .get(mImageHandlerQueue.size() - 1)
                .getCaptureState()
                .equals(captureState)) {
            return;
        }

        final var imageHandler = createImageHandler(captureState);

        assert mVirtualDisplay != null;
        mVirtualDisplay.resize(captureState.width, captureState.height, captureState.dpi);
        mVirtualDisplay.setSurface(imageHandler.getSurface());
    }

    private void createListener(CaptureState captureState) {
        final var imageHandler = createImageHandler(captureState);

        assert mMediaProjection != null;
        assert mVirtualDisplay == null;
        mVirtualDisplay =
                mMediaProjection.createVirtualDisplay(
                        "ScreenCapture",
                        captureState.width,
                        captureState.height,
                        captureState.dpi,
                        DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR,
                        imageHandler.getSurface(),
                        null,
                        null);
    }

    // ImageHandler.Delegate
    @Override
    public void onRgbaFrameAvailable(
            ImageHandler imageHandler,
            Runnable releaseCb,
            long timestampNs,
            Plane plane,
            Rect cropRect) {
        // If the native side was destroyed, then exit without calling JNI methods.
        final var nativePtr = mNativeDesktopCapturerAndroid;
        if (nativePtr == null) return;

        // Don't close old `ImageHandler`s until we have a Image written to the new
        // Image handler. This is to make sure that if the OS is still trying to write
        // to an older Surface from `ImageReader` it can.
        closeImageHandlersBefore(imageHandler);

        ScreenCaptureJni.get()
                .onRgbaFrameAvailable(
                        nativePtr,
                        releaseCb,
                        timestampNs,
                        plane.getBuffer(),
                        plane.getPixelStride(),
                        plane.getRowStride(),
                        cropRect.left,
                        cropRect.top,
                        cropRect.right,
                        cropRect.bottom);
    }

    @Override
    public void onI420FrameAvailable(
            ImageHandler imageHandler,
            Runnable releaseCb,
            long timestampNs,
            Plane[] planes,
            Rect cropRect) {
        // If the native side was destroyed, then exit without calling JNI methods.
        final var nativePtr = mNativeDesktopCapturerAndroid;
        if (nativePtr == null) return;

        // Don't close old `ImageHandler`s until we have a Image written to the new
        // Image handler. This is to make sure that if the OS is still trying to write
        // to an older Surface from `ImageReader` it can.
        closeImageHandlersBefore(imageHandler);

        ScreenCaptureJni.get()
                .onI420FrameAvailable(
                        nativePtr,
                        releaseCb,
                        timestampNs,
                        planes[0].getBuffer(),
                        planes[0].getPixelStride(),
                        planes[0].getRowStride(),
                        planes[1].getBuffer(),
                        planes[1].getPixelStride(),
                        planes[1].getRowStride(),
                        planes[2].getBuffer(),
                        planes[2].getPixelStride(),
                        planes[2].getRowStride(),
                        cropRect.left,
                        cropRect.top,
                        cropRect.right,
                        cropRect.bottom);
    }

    @Override
    public void onClose(ImageHandler imageHandler) {
        final boolean removed = mImageHandlerQueue.remove(imageHandler);
        assert removed;
    }

    @Override
    public void recreateImageHandler(CaptureState captureState) {
        // If the native side was destroyed, then don't bother recreating the ImageHandler.
        if (mNativeDesktopCapturerAndroid == null) return;

        recreateListener(captureState);
    }

    @NativeMethods
    interface Natives {
        void onRgbaFrameAvailable(
                JniPtr<NativeDesktopCapturerAndroid> self,
                Runnable releaseCb,
                long timestampNs,
                ByteBuffer buf,
                int pixelStride,
                int rowStride,
                int left,
                int top,
                int right,
                int bottom);

        void onI420FrameAvailable(
                JniPtr<NativeDesktopCapturerAndroid> self,
                Runnable releaseCb,
                long timestampNs,
                ByteBuffer yBuffer,
                int yPixelStride,
                int yRowStride,
                ByteBuffer uBuffer,
                int uPixelStride,
                int uRowStride,
                ByteBuffer vBuffer,
                int vPixelStride,
                int vRowStride,
                int left,
                int top,
                int right,
                int bottom);

        void onStop(JniPtr<NativeDesktopCapturerAndroid> self);
    }
}
