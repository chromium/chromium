// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.scene_layer;

import static org.chromium.build.NullUtil.assumeNonNull;

import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayer;

/**
 * A solid color scene layer to use as a background for a layout without other composited content.
 */
@JNINamespace("android")
@NullMarked
public class SolidColorSceneLayer extends SceneLayer {
    @JniType("::android::SolidColorSceneLayer")
    @VisibleForTesting
    public interface NativeSolidColorSceneLayer extends JniTypeToken {}

    /**
     * Typed, non-owning alias of the native object. The native object is owned by {@link
     * SceneLayer} and freed in {@link SceneLayer#destroy()}; this handle must be released first.
     */
    private @Nullable JniRawPtr<NativeSolidColorSceneLayer> mNativePtr;

    /**
     * Set a background color for the scene layer.
     *
     * @param backgroundColor The {@link ColorInt} for the color to set.
     */
    public void setBackgroundColor(@ColorInt int backgroundColor) {
        SolidColorSceneLayerJni.get()
                .setBackgroundColor(assumeNonNull(mNativePtr), backgroundColor);
    }

    @Override
    protected void initializeNative() {
        if (mNativePtr == null) {
            mNativePtr = SolidColorSceneLayerJni.get().init(this);
        }
        assert mNativePtr != null;
    }

    @Override
    public void destroy() {
        if (mNativePtr != null) {
            mNativePtr.release();
            mNativePtr = null;
        }
        super.destroy();
    }

    @NativeMethods
    @VisibleForTesting
    public interface Natives {
        JniRawPtr<NativeSolidColorSceneLayer> init(SolidColorSceneLayer self);

        void setBackgroundColor(JniPtr<NativeSolidColorSceneLayer> self, int backgroundColor);
    }
}
