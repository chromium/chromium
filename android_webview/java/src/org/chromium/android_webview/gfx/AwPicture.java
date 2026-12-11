// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.gfx;

import android.graphics.Canvas;
import android.graphics.Picture;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.android_webview.CleanupReference;
import org.chromium.build.annotations.NullMarked;

import java.io.OutputStream;

/**
 * A simple wrapper around a SkPicture, that allows final rendering to be performed using the
 * chromium skia library.
 */
@JNINamespace("android_webview")
@NullMarked
public class AwPicture extends Picture {
    @JniType("::android_webview::AwPicture")
    public interface NativeAwPicture extends JniTypeToken {}

    private final JniUniquePtr<NativeAwPicture> mNativeAwPicture;

    /**
     * @param nativeAwPicture is an instance of the AwPicture native class. Ownership is taken by
     *     this java instance.
     */
    public AwPicture(JniUniquePtr<NativeAwPicture> nativeAwPicture) {
        mNativeAwPicture = nativeAwPicture;
        // Constructor has side-effects, so no need to store this in a field.
        new CleanupReference(this, (e) -> nativeAwPicture.destroy());
    }

    @Override
    public Canvas beginRecording(int width, int height) {
        throw new IllegalStateException("Unsupported in AwPicture");
    }

    @Override
    public void endRecording() {
        // Intentional no-op. The native picture ended recording prior to java c'tor call.
    }

    @Override
    public int getWidth() {
        return AwPictureJni.get().getWidth(mNativeAwPicture);
    }

    @Override
    public int getHeight() {
        return AwPictureJni.get().getHeight(mNativeAwPicture);
    }

    @Override
    public void draw(Canvas canvas) {
        AwPictureJni.get().draw(mNativeAwPicture, canvas);
    }

    @SuppressWarnings("deprecation")
    public void writeToStream(OutputStream stream) {
        throw new IllegalStateException("Unsupported in AwPicture");
    }

    @NativeMethods
    interface Natives {
        int getWidth(JniPtr<NativeAwPicture> self);

        int getHeight(JniPtr<NativeAwPicture> self);

        void draw(JniPtr<NativeAwPicture> self, Canvas canvas);
    }
}
