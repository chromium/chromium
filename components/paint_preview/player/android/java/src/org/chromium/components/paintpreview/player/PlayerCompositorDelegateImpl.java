// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.paintpreview.player;

import android.graphics.Bitmap;
import android.graphics.Point;
import android.graphics.Rect;
import android.text.TextUtils;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.base.SysUtils;
import org.chromium.base.TraceEvent;
import org.chromium.base.UnguessableToken;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.paintpreview.browser.NativePaintPreviewServiceProvider;
import org.chromium.ui.accessibility.NativeAXTreeUpdate;
import org.chromium.url.GURL;

/**
 * This class and its native counterpart (player_compositor_delegate.cc) communicate with the Paint
 * Preview compositor.
 */
@JNINamespace("paint_preview")
@NullMarked
public class PlayerCompositorDelegateImpl implements PlayerCompositorDelegate {
    @JniType("::paint_preview::PlayerCompositorDelegateAndroid")
    interface NativePlayerCompositorDelegateAndroid extends JniTypeToken {}

    private static final int LOW_MEMORY_THRESHOLD_KB = 2048;

    private final CompositorListener mCompositorListener;
    private @Nullable JniUniquePtr<NativePlayerCompositorDelegateAndroid>
            mNativePlayerCompositorDelegate;

    public PlayerCompositorDelegateImpl(
            NativePaintPreviewServiceProvider service,
            long nativeCaptureResultPtr,
            GURL url,
            String directoryKey,
            boolean mainFrameMode,
            CompositorListener compositorListener,
            Callback<Integer> compositorErrorCallback) {
        mCompositorListener = compositorListener;
        if (service != null && service.getNativeBaseService() != 0) {
            TraceEvent.begin("PlayerCompositorDelegateImplJni.initialize()");
            mNativePlayerCompositorDelegate =
                    PlayerCompositorDelegateImplJni.get()
                            .initialize(
                                    this,
                                    service.getNativeBaseService(),
                                    nativeCaptureResultPtr,
                                    url.getSpec(),
                                    directoryKey,
                                    mainFrameMode,
                                    compositorErrorCallback,
                                    SysUtils.amountOfPhysicalMemoryKB() < LOW_MEMORY_THRESHOLD_KB);
            TraceEvent.end("PlayerCompositorDelegateImplJni.initialize()");
        }
        // TODO(crbug.com/40106234): Handle initialization errors when
        // mNativePlayerCompositorDelegate == null.
    }

    @CalledByNative
    void onCompositorReady(
            @JniType("base::UnguessableToken") UnguessableToken rootFrameGuid,
            @JniType("std::vector<base::UnguessableToken>") UnguessableToken[] frameGuids,
            @JniType("std::vector") int[] frameContentSize,
            @JniType("std::vector") int[] scrollOffsets,
            @JniType("std::vector") int[] subFramesCount,
            @JniType("std::vector<base::UnguessableToken>") UnguessableToken[] subFrameGuids,
            @JniType("std::vector") int[] subFrameClipRects,
            float pageScaleFactor,
            @Nullable JniUniquePtr<NativeAXTreeUpdate> nativeAxTree) {
        mCompositorListener.onCompositorReady(
                rootFrameGuid,
                frameGuids,
                frameContentSize,
                scrollOffsets,
                subFramesCount,
                subFrameGuids,
                subFrameClipRects,
                pageScaleFactor,
                nativeAxTree);
    }

    @Override
    public int requestBitmap(
            @Nullable UnguessableToken frameGuid,
            Rect clipRect,
            float scaleFactor,
            Callback<Bitmap> bitmapCallback,
            Runnable errorCallback) {
        if (mNativePlayerCompositorDelegate == null) {
            return -1;
        }

        return PlayerCompositorDelegateImplJni.get()
                .requestBitmap(
                        mNativePlayerCompositorDelegate,
                        frameGuid,
                        bitmapCallback,
                        errorCallback,
                        scaleFactor,
                        clipRect.left,
                        clipRect.top,
                        clipRect.width(),
                        clipRect.height());
    }

    @Override
    public int requestBitmap(
            Rect clipRect,
            float scaleFactor,
            Callback<Bitmap> bitmapCallback,
            Runnable errorCallback) {
        return requestBitmap(null, clipRect, scaleFactor, bitmapCallback, errorCallback);
    }

    @Override
    public boolean cancelBitmapRequest(int requestId) {
        if (mNativePlayerCompositorDelegate == null) {
            return false;
        }

        return PlayerCompositorDelegateImplJni.get()
                .cancelBitmapRequest(mNativePlayerCompositorDelegate, requestId);
    }

    @Override
    public void cancelAllBitmapRequests() {
        if (mNativePlayerCompositorDelegate == null) {
            return;
        }

        PlayerCompositorDelegateImplJni.get()
                .cancelAllBitmapRequests(mNativePlayerCompositorDelegate);
    }

    @Override
    public @Nullable GURL onClick(UnguessableToken frameGuid, int x, int y) {
        if (mNativePlayerCompositorDelegate == null) {
            return null;
        }

        String url =
                PlayerCompositorDelegateImplJni.get()
                        .onClick(mNativePlayerCompositorDelegate, frameGuid, x, y);
        if (TextUtils.isEmpty(url)) return null;

        return new GURL(url);
    }

    @Override
    public Point getRootFrameOffsets() {
        if (mNativePlayerCompositorDelegate == null) {
            return new Point();
        }

        int[] offsets =
                PlayerCompositorDelegateImplJni.get()
                        .getRootFrameOffsets(mNativePlayerCompositorDelegate);
        return new Point(offsets[0], offsets[1]);
    }

    @Override
    public void setCompressOnClose(boolean compressOnClose) {
        if (mNativePlayerCompositorDelegate == null) {
            return;
        }

        PlayerCompositorDelegateImplJni.get()
                .setCompressOnClose(mNativePlayerCompositorDelegate, compressOnClose);
    }

    @Override
    public void destroy() {
        if (mNativePlayerCompositorDelegate == null) {
            return;
        }

        mNativePlayerCompositorDelegate.destroy();
        mNativePlayerCompositorDelegate = null;
    }

    @NativeMethods
    interface Natives {
        JniUniquePtr<NativePlayerCompositorDelegateAndroid> initialize(
                PlayerCompositorDelegateImpl caller,
                long nativePaintPreviewBaseService,
                long captureResultPtr,
                @JniType("std::string") String urlSpec,
                @JniType("std::string") String directoryKey,
                boolean mainFrameMode,
                @JniType("base::OnceCallback<void(int32_t)>")
                        Callback<Integer> compositorErrorCallback,
                boolean isLowMemory);

        int requestBitmap(
                JniPtr<NativePlayerCompositorDelegateAndroid> self,
                @JniType("std::optional<base::UnguessableToken>")
                        @Nullable UnguessableToken frameGuid,
                Callback<Bitmap> bitmapCallback,
                @JniType("base::OnceClosure") Runnable errorCallback,
                float scaleFactor,
                int clipX,
                int clipY,
                int clipWidth,
                int clipHeight);

        boolean cancelBitmapRequest(
                JniPtr<NativePlayerCompositorDelegateAndroid> self, int requestId);

        void cancelAllBitmapRequests(JniPtr<NativePlayerCompositorDelegateAndroid> self);

        @JniType("std::string")
        String onClick(
                JniPtr<NativePlayerCompositorDelegateAndroid> self,
                @JniType("std::optional<base::UnguessableToken>")
                        @Nullable UnguessableToken frameGuid,
                int x,
                int y);

        @JniType("std::vector<int32_t>")
        int[] getRootFrameOffsets(JniPtr<NativePlayerCompositorDelegateAndroid> self);

        void setCompressOnClose(
                JniPtr<NativePlayerCompositorDelegateAndroid> self, boolean compressOnClose);
    }
}
