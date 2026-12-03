// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.ContentResolver;
import android.net.Uri;
import android.provider.MediaStore;

import androidx.annotation.AnyThread;
import androidx.annotation.GuardedBy;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.android_webview.common.Lifetime;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * A download started in a WebView that has a download handler set.
 *
 * <p>WebView keeps receiving the response body into a temporary file until the embedder either
 * calls {@link #saveTo} to write the download to a destination of its choice, or {@link #cancel()}
 * to reject it. If the embedder drops this object without calling either, the download is cancelled
 * when the object is garbage collected. Once {@link #saveTo} has been called, WebView keeps the
 * download alive until the outcome has been reported.
 *
 * <p>All methods can be called on any thread. {@link #saveTo} and {@link #cancel()} do their work
 * on the UI thread, and post it there if called on another thread.
 */
@JNINamespace("android_webview")
@Lifetime.Temporary
@NullMarked
public final class AwWebDownload {
    @JniType("::android_webview::AwWebDownload")
    interface NativeAwWebDownload extends JniTypeToken {}

    /** Receives the outcome of {@link #saveTo}. Called on the UI thread. */
    public interface SaveCallback {
        /**
         * Called with the size of the saved file in bytes, i.e. the number of bytes written to the
         * destination. This is not the number of bytes received over the network, which differs for
         * compressed responses or for transfers that were retried.
         */
        void onSuccess(long totalBytes);

        void onError(@AwWebDownloadResult int errorCode);
    }

    private final String mUrl;
    private final String mMimeType;
    private final long mContentLength;
    private final String mSuggestedFilename;
    private final boolean mIsExplicitDownload;
    private final boolean mIsForMainFrame;
    private final boolean mHasGesture;

    // Only accessed on the UI thread.
    private @Nullable JniUniquePtr<NativeAwWebDownload> mNativeAwWebDownload;
    // Responsible for deleting the native peer.
    private @Nullable CleanupReference mCleanupReference;
    private @Nullable SaveCallback mSaveCallback;

    private final Object mLock = new Object();

    @GuardedBy("mLock")
    private boolean mSaveRequested;

    @GuardedBy("mLock")
    private boolean mCancelled;

    AwWebDownload(
            JniUniquePtr<NativeAwWebDownload> nativeAwWebDownload,
            String url,
            String mimeType,
            long contentLength,
            String suggestedFilename,
            boolean isExplicitDownload,
            boolean isForMainFrame,
            boolean hasGesture) {
        mUrl = url;
        mMimeType = mimeType;
        mContentLength = contentLength;
        mSuggestedFilename = suggestedFilename;
        mIsExplicitDownload = isExplicitDownload;
        mIsForMainFrame = isForMainFrame;
        mHasGesture = hasGesture;
        mNativeAwWebDownload = nativeAwWebDownload;
        mCleanupReference = new CleanupReference(this, (unused) -> nativeAwWebDownload.destroy());
    }

    /** Returns the URL of the download (after redirects). */
    public String getUrl() {
        return mUrl;
    }

    /** Returns the MIME type of the download, which may be empty. */
    public String getMimeType() {
        return mMimeType;
    }

    /** Returns the expected size of the response body in bytes, or -1 if unknown. */
    public long getContentLength() {
        return mContentLength;
    }

    /** Returns the filename WebView would suggest for the download. */
    public String getSuggestedFilename() {
        return mSuggestedFilename;
    }

    public boolean isExplicitDownload() {
        return mIsExplicitDownload;
    }

    public boolean isForMainFrame() {
        return mIsForMainFrame;
    }

    public boolean hasGesture() {
        return mHasGesture;
    }

    /**
     * Writes the download to {@code destination}, which must be a {@code file://} Uri with an
     * absolute path or a {@code content://} MediaStore item. {@code callback} is called exactly
     * once on the UI thread, possibly before this method returns. If the download fails or is
     * cancelled, WebView deletes what it wrote to {@code destination}.
     *
     * @throws IllegalStateException if called more than once, or after {@link #cancel()}.
     * @throws IllegalArgumentException if {@code destination} is not supported.
     */
    @AnyThread
    public void saveTo(Uri destination, SaveCallback callback) {
        String target = toDownloadTarget(destination);
        synchronized (mLock) {
            if (mSaveRequested) {
                throw new IllegalStateException("saveTo() may only be called once.");
            }
            if (mCancelled) {
                throw new IllegalStateException("saveTo() may not be called after cancel().");
            }
            mSaveRequested = true;
        }
        PostTask.runOrPostTask(TaskTraits.UI_DEFAULT, () -> saveToOnUiThread(target, callback));
    }

    /**
     * Cancels the download, before or after {@link #saveTo}. If a {@link #saveTo} request is in
     * flight, its callback receives {@link AwWebDownloadResult#ERROR_CANCELLED}, possibly before
     * this method returns. Calling this more than once, or after the download finished, has no
     * effect. {@link #saveTo} may not be called afterwards.
     */
    @AnyThread
    public void cancel() {
        boolean saveRequested;
        synchronized (mLock) {
            mCancelled = true;
            saveRequested = mSaveRequested;
        }
        PostTask.runOrPostTask(TaskTraits.UI_DEFAULT, () -> cancelOnUiThread(saveRequested));
    }

    private void saveToOnUiThread(String target, SaveCallback callback) {
        mSaveCallback = callback;
        // Once saveTo() has been called, only onFinished() destroys the native peer.
        AwWebDownloadJni.get().saveTo(assumeNonNull(mNativeAwWebDownload), this, target);
    }

    private void cancelOnUiThread(boolean saveRequested) {
        if (mNativeAwWebDownload == null) return;
        AwWebDownloadJni.get().cancel(mNativeAwWebDownload);
        // With a saveTo() request, onFinished() destroys the native peer. The request may not have
        // reached the UI thread yet, in which case native saveTo() reports ERROR_CANCELLED.
        if (!saveRequested) destroyNative();
    }

    @CalledByNative
    private void onFinished(
            @JniType("::android_webview::AwWebDownload::Result") @AwWebDownloadResult int result,
            long totalBytes) {
        destroyNative();
        if (mSaveCallback == null) return;
        if (result == AwWebDownloadResult.SUCCESS) {
            mSaveCallback.onSuccess(totalBytes);
        } else {
            mSaveCallback.onError(result);
        }
        mSaveCallback = null;
    }

    private void destroyNative() {
        mNativeAwWebDownload = null;
        if (mCleanupReference != null) {
            mCleanupReference.cleanupNow();
            mCleanupReference = null;
        }
    }

    /** Converts a supported destination Uri into the path or URI string used by native code. */
    private static String toDownloadTarget(Uri destination) {
        Uri uri = destination.normalizeScheme();
        String scheme = uri.getScheme();
        // file:// Uri with an absolute path.
        if (ContentResolver.SCHEME_FILE.equals(scheme)) {
            String path = uri.getPath();
            if (path == null || !path.startsWith("/")) {
                throw new IllegalArgumentException(
                        "file:// destination must have an absolute path: " + destination);
            }
            return path;
        }
        // MediaStore item.
        if (ContentResolver.SCHEME_CONTENT.equals(scheme)
                && MediaStore.AUTHORITY.equals(uri.getAuthority())) {
            return uri.toString();
        }
        throw new IllegalArgumentException(
                "Unsupported download destination (expected a file:// Uri or a MediaStore item): "
                        + destination);
    }

    @NativeMethods
    interface Natives {
        void saveTo(
                JniPtr<NativeAwWebDownload> self,
                AwWebDownload javaDownload,
                @JniType("std::string") String target);

        void cancel(JniPtr<NativeAwWebDownload> self);
    }
}
