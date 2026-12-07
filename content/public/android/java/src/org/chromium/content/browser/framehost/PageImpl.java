// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.framehost;

import android.util.LongSparseArray;

import androidx.annotation.AnyThread;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.Page;
import org.chromium.content_public.browser.PageState;
import org.chromium.url.GURL;

/**
 * JNI bridge with content::Page
 *
 * <p>All methods should be called on the UI thread with exception to getMostRecentPageState
 */
@JNINamespace("content")
@NullMarked
public class PageImpl implements Page {
    @JniType("::content::PageProxy")
    public interface NativePageProxy extends JniTypeToken {}

    // Using ScopedJavaGlobalRef in the owning C++ object to keep the Java object alive consumes an
    // entry per instance in the finite global ref table. This scales poorly with a large number of
    // WebContents. As a workaround, an entry is kept in a static map keyed by a Java-assigned peer
    // ID to prevent garbage collection.
    private static final LongSparseArray<PageImpl> sPages = new LongSparseArray<>();
    private static long sNextPeerId = 1;

    private boolean mIsPrerendering;
    private GURL mUrl = GURL.emptyGURL();
    private final long mPeerId;
    private @Nullable JniRawPtr<NativePageProxy> mNativePageProxy;

    private @Nullable PageDeletionListener mListener;

    // Holds the most recent PageState snapshot taken, this is taken every time mUrl changes
    private volatile PageState mMostRecentPageState;

    @Override
    public void setPageDeletionListener(PageDeletionListener listener) {
        mListener = listener;
    }

    /**
     * @param nativePageProxy Pointer to the native {@code PageProxy}. Should only be {@code null}
     *     in tests.
     */
    public PageImpl(
            long peerId,
            @Nullable JniRawPtr<NativePageProxy> nativePageProxy,
            boolean isPrerendering) {
        mPeerId = peerId;
        mNativePageProxy = nativePageProxy;
        mIsPrerendering = isPrerendering;

        takePageSnapshot();
    }

    @CalledByNative
    private static long createAndGetPeerId(
            JniRawPtr<NativePageProxy> nativePageProxy, boolean isPrerendering) {
        long peerId = sNextPeerId++;
        PageImpl page = new PageImpl(peerId, nativePageProxy, isPrerendering);
        assert sPages.get(peerId) == null;
        sPages.put(peerId, page);
        return peerId;
    }

    /** The C++ page is about to be deleted. */
    @CalledByNative
    private void willDeletePage(boolean isPrerendering) {
        mIsPrerendering = isPrerendering;
        if (mListener != null) {
            mListener.onWillDeletePage(this);
        }
    }

    @CalledByNative
    private void destroy() {
        assert mPeerId != 0;
        if (mNativePageProxy != null) {
            mNativePageProxy.release();
            mNativePageProxy = null;
        }
        var removedValue = sPages.get(mPeerId);
        sPages.remove(mPeerId);
        assert removedValue == this;
    }

    @Override
    public boolean isPrerendering() {
        return mIsPrerendering;
    }

    @Override
    public void setIsPrerendering(boolean isPrerendering) {
        mIsPrerendering = isPrerendering;
    }

    @Override
    public GURL getUrl() {
        return mUrl;
    }

    @Override
    public void setUrl(GURL url) {
        mUrl = url;
        takePageSnapshot();
    }

    @CalledByNative
    private static @Nullable PageImpl getJavaObject(long peerId) {
        return sPages.get(peerId);
    }

    @Override
    @AnyThread
    public PageState getMostRecentPageState() {
        return mMostRecentPageState;
    }

    @Override
    public void getCanonicalUrl(Callback<@Nullable GURL> callback) {
        if (mNativePageProxy == null) {
            callback.onResult(null);
            return;
        }
        PageImplJni.get().getCanonicalUrl(mNativePageProxy, callback);
    }

    /** Take a snapshot of the current state of Page */
    private void takePageSnapshot() {
        mMostRecentPageState = new PageState(this, mUrl);
    }

    @NativeMethods
    interface Natives {
        void getCanonicalUrl(
                JniPtr<NativePageProxy> self,
                @JniType("base::OnceCallback<void(const std::optional<GURL>&)>")
                        Callback<@Nullable GURL> callback);
    }
}
