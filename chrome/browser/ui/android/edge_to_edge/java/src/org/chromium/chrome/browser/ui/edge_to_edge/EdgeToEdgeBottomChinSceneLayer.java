// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.ui.edge_to_edge;

import static org.chromium.build.NullUtil.assertNonNull;

import android.graphics.RectF;

import androidx.annotation.ColorInt;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.OffsetTag;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.layouts.SceneOverlay;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayer;
import org.chromium.chrome.browser.layouts.scene_layer.SceneOverlayLayer;
import org.chromium.ui.resources.ResourceManager;

/**
 * The Java component for the CC layer showing the edge-to-edge bottom chin, a scrollable view that
 * visually imitates the bottom OS navigation bar. This layer will simply show a solid block of
 * color of a particular height extending across the width of the screen viewport.
 */
@JNINamespace("android")
@NullMarked
public class EdgeToEdgeBottomChinSceneLayer extends SceneOverlayLayer implements SceneOverlay {
    @JniType("::android::EdgeToEdgeBottomChinSceneLayer")
    interface NativeEdgeToEdgeBottomChinSceneLayer extends JniTypeToken {}

    /** Handle to the native side of this class. */
    private @Nullable JniRawPtr<NativeEdgeToEdgeBottomChinSceneLayer> mNativePtr;

    /** Whether the {@link SceneLayer} is visible. */
    private boolean mIsVisible;

    private boolean mCanShow;

    /** The color used for the bottom chin. */
    private int mColor;

    /** The height for the {@link SceneLayer} in px. */
    private int mHeight;

    /** The current Y offset to apply to the bottom chin in px. */
    private int mCurrentYOffsetPx;

    /** Attributes for the divider. */
    private int mDividerColor;

    /** The tag indicating that this layer should be moved by viz. */
    private @Nullable OffsetTag mOffsetTag;

    /** Whether the bottom chin has constraint applied that changes its scrollability. */
    private boolean mHasConstraint;

    private final @Nullable Runnable mRequestRenderRunnable;

    /**
     * Build a bottom chin scene layer.
     *
     * @param requestRenderRunnable Optional runnable that requests a re-render of the scene
     *     overlay.
     */
    public EdgeToEdgeBottomChinSceneLayer(@Nullable Runnable requestRenderRunnable) {
        mRequestRenderRunnable = requestRenderRunnable;
    }

    /**
     * Set the view's offset from the bottom of the screen in px. An offset of 0 means the view is
     * completely visible. An increasing offset will move the view down.
     *
     * @param offsetPx The view's offset in px.
     */
    public void setYOffset(int offsetPx) {
        mCurrentYOffsetPx = offsetPx;
    }

    /**
     * @param visible Whether this {@link SceneLayer} is visible.
     */
    public void setIsVisible(boolean visible) {
        mIsVisible = visible;
        if (mRequestRenderRunnable != null) {
            mRequestRenderRunnable.run();
        }
    }

    public void setCanShow(boolean canShow) {
        mCanShow = canShow;
    }

    /**
     * @param height The height for this {@link SceneLayer}. This new height will apply as of the
     *     next scene layer update, which is requested immediately.
     */
    public void setHeight(int height) {
        mHeight = height;
        if (mRequestRenderRunnable != null) {
            mRequestRenderRunnable.run();
        }
    }

    /**
     * @param color The new color for the bottom chin. This new color will apply as of the next
     *     scene layer update, which is requested immediately.
     */
    public void setColor(@ColorInt int color) {
        mColor = color;
        if (mRequestRenderRunnable != null) {
            mRequestRenderRunnable.run();
        }
    }

    /**
     * Set the color for the divider. This new color will apply as of the next scene layer update,
     * which is requested immediately.
     *
     * @see #setDividerVisible(boolean)
     */
    public void setDividerColor(@ColorInt int dividerColor) {
        mDividerColor = dividerColor;
        if (mRequestRenderRunnable != null) {
            mRequestRenderRunnable.run();
        }
    }

    /** Whether there are safe area constraint for the bottom chin. */
    public void setHasConstraint(boolean hasConstraint) {
        mHasConstraint = hasConstraint;
    }

    /**
     * @param offsetTag The view's OffsetTag, indicating that this layer will be moved by viz.
     */
    public void setOffsetTag(OffsetTag offsetTag) {
        mOffsetTag = offsetTag;
    }

    @Override
    protected void initializeNative() {
        if (mNativePtr == null) {
            mNativePtr = EdgeToEdgeBottomChinSceneLayerJni.get().init(this);
        }
        assert mNativePtr != null;
    }

    @Override
    public void destroy() {
        if (mNativePtr == null) return;
        mNativePtr.release();
        mNativePtr = null;
        super.destroy();
    }

    @Override
    public void setContentTree(SceneLayer contentTree) {
        EdgeToEdgeBottomChinSceneLayerJni.get()
                .setContentTree(assertNonNull(mNativePtr), contentTree);
    }

    @Override
    public SceneOverlayLayer getUpdatedSceneOverlayTree(
            RectF viewport, RectF visibleViewport, ResourceManager resourceManager) {
        EdgeToEdgeBottomChinSceneLayerJni.get()
                .updateEdgeToEdgeBottomChinLayer(
                        assertNonNull(mNativePtr),
                        (int) viewport.width(),
                        mHeight,
                        mColor,
                        mDividerColor,
                        viewport.height() + mCurrentYOffsetPx,
                        mHasConstraint,
                        mOffsetTag);

        return this;
    }

    @Override
    public boolean isSceneOverlayTreeShowing() {
        if (ChromeFeatureList.sBottomControlsJankImprovement.isEnabled()) {
            return mCanShow;
        }
        return mIsVisible;
    }

    @Override
    public void onSizeChanged(
            float width, float height, float visibleViewportOffsetY, int orientation) {}

    @NativeMethods
    interface Natives {
        JniRawPtr<NativeEdgeToEdgeBottomChinSceneLayer> init(EdgeToEdgeBottomChinSceneLayer self);

        void setContentTree(
                JniPtr<NativeEdgeToEdgeBottomChinSceneLayer> self,
                @JniType("android::SceneLayer*") SceneLayer contentTree);

        void updateEdgeToEdgeBottomChinLayer(
                JniPtr<NativeEdgeToEdgeBottomChinSceneLayer> self,
                int containerWidth,
                int containerHeight,
                int colorARGB,
                int dividerColor,
                float yOffset,
                boolean hasConstraint,
                @JniType("viz::OffsetTag") @Nullable OffsetTag offsetTag);
    }
}
