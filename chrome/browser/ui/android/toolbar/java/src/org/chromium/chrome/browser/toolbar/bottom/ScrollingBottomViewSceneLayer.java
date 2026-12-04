// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.bottom;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.graphics.RectF;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.OffsetTag;
import org.chromium.chrome.browser.layouts.SceneOverlay;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayer;
import org.chromium.chrome.browser.layouts.scene_layer.SceneOverlayLayer;
import org.chromium.components.browser_ui.widget.ViewResourceFrameLayout;
import org.chromium.ui.resources.ResourceManager;

/**
 * A composited view that sits at the bottom of the screen and listens to changes in the browser
 * controls. When visible, the view will mimic the behavior of the top browser controls when
 * scrolling.
 */
@JNINamespace("android")
@NullMarked
public class ScrollingBottomViewSceneLayer extends SceneOverlayLayer implements SceneOverlay {
    @JniType("::android::ScrollingBottomViewSceneLayer")
    interface NativeScrollingBottomViewSceneLayer extends JniTypeToken {}

    /** Handle to the native side of this class. */
    private @Nullable JniRawPtr<NativeScrollingBottomViewSceneLayer> mNativePtr;

    /** The resource ID used to reference the view bitmap in native. */
    private final int mResourceId;

    /** The height of the view's top shadow. */
    private final int mTopShadowHeightPx;

    /** The current Y offset of the bottom view in px. */
    private int mCurrentYOffsetPx;

    /** The current X offset of the bottom view in px. */
    private int mCurrentXOffsetPx;

    /** Whether the {@link SceneLayer}is visible. */
    private boolean mIsVisible;

    /** The OffsetTag indicating that this layer will be moved by viz. */
    private @Nullable OffsetTag mOffsetTag;

    /** The {@link ViewResourceFrameLayout} that this scene layer represents. */
    private final ViewResourceFrameLayout mBottomView;

    /** Whether the shadow should be visible. */
    private boolean mShowShadow = true;

    /** The bottom padding of the view in px, used for EdgeToEdge. */
    private int mBottomPaddingPx;

    /** The height of the unpadded content in px. */
    private int mContentHeightPx;

    /**
     * Build a composited bottom view layer.
     *
     * @param bottomView The view used to generate the composited version.
     * @param topShadowHeightPx The height of the shadow on the top of the view in px if it exists.
     */
    public ScrollingBottomViewSceneLayer(
            ViewResourceFrameLayout bottomView, int topShadowHeightPx) {
        mBottomView = bottomView;
        mResourceId = mBottomView.getId();
        mTopShadowHeightPx = topShadowHeightPx;
        mIsVisible = true;
    }

    /**
     * Build a copy of an existing {@link ScrollingBottomViewSceneLayer}.
     *
     * @param sceneLayer The existing scene layer to copy. This only copies the source view,
     *     resource ID, and shadow height. All other state is ignored.
     */
    public ScrollingBottomViewSceneLayer(ScrollingBottomViewSceneLayer sceneLayer) {
        this(sceneLayer.mBottomView, sceneLayer.mTopShadowHeightPx);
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
     * @param offsetPx The view's X translation in px.
     */
    public void setXOffset(int offsetPx) {
        mCurrentXOffsetPx = offsetPx;
    }

    /**
     * @param offsetTag The view's OffsetTag, indicating that this layer will be moved by viz.
     */
    public void setOffsetTag(OffsetTag offsetTag) {
        mOffsetTag = offsetTag;
    }

    /**
     * @param visible Whether this {@link SceneLayer} is visible.
     */
    public void setIsVisible(boolean visible) {
        mIsVisible = visible;
    }

    /**
     * @param show Whether the shadow should be visible.
     */
    public void setShowShadow(boolean show) {
        mShowShadow = show;
    }

    /**
     * @param paddingPx The view's bottom padding in px.
     */
    public void setBottomPadding(int paddingPx) {
        mBottomPaddingPx = paddingPx;
    }

    /**
     * @param contentHeightPx The view's unpadded content height in px.
     */
    public void setContentHeight(int contentHeightPx) {
        mContentHeightPx = contentHeightPx;
    }

    @Override
    protected void initializeNative() {
        if (mNativePtr == null) {
            mNativePtr = ScrollingBottomViewSceneLayerJni.get().init(this);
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
        ScrollingBottomViewSceneLayerJni.get()
                .setContentTree(assumeNonNull(mNativePtr), contentTree);
    }

    @Override
    public SceneOverlayLayer getUpdatedSceneOverlayTree(
            RectF viewport, RectF visibleViewport, ResourceManager resourceManager) {
        ScrollingBottomViewSceneLayerJni.get()
                .updateScrollingBottomViewLayer(
                        assumeNonNull(mNativePtr),
                        resourceManager,
                        mResourceId,
                        mTopShadowHeightPx,
                        mCurrentXOffsetPx,
                        viewport.height() + mCurrentYOffsetPx,
                        mShowShadow,
                        mOffsetTag,
                        mBottomPaddingPx,
                        mContentHeightPx);

        return this;
    }

    @Override
    public boolean isSceneOverlayTreeShowing() {
        // If the offset is greater than the toolbar's height, don't draw the layer.
        return mIsVisible && mCurrentYOffsetPx < mBottomView.getHeight() - mTopShadowHeightPx;
    }

    @Override
    public void onSizeChanged(
            float width, float height, float visibleViewportOffsetY, int orientation) {}

    @NativeMethods
    interface Natives {
        JniRawPtr<NativeScrollingBottomViewSceneLayer> init(ScrollingBottomViewSceneLayer self);

        void setContentTree(
                JniPtr<NativeScrollingBottomViewSceneLayer> self,
                @JniType("android::SceneLayer*") SceneLayer contentTree);

        void updateScrollingBottomViewLayer(
                JniPtr<NativeScrollingBottomViewSceneLayer> self,
                @JniType("ui::ResourceManager*") ResourceManager resourceManager,
                int viewResourceId,
                int shadowHeightPx,
                float xOffset,
                float yOffset,
                boolean showShadow,
                @JniType("viz::OffsetTag") @Nullable OffsetTag offsetTag,
                int bottomPadding,
                int contentHeight);
    }
}
