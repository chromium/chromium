// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.top;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.graphics.Rect;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.OffsetTag;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayer;
import org.chromium.chrome.browser.layouts.scene_layer.SceneOverlayLayer;
import org.chromium.components.browser_ui.widget.ClipDrawableProgressBar.DrawingInfo;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.resources.ResourceManager;

import java.util.function.Supplier;

/** A SceneLayer to render the top toolbar. This is the "view" piece of the top toolbar overlay. */
@JNINamespace("android")
@NullMarked
public class TopToolbarSceneLayer extends SceneOverlayLayer {
    private static final Rect EMPTY_RECT = new Rect();

    @JniType("::android::TopToolbarSceneLayer")
    interface NativeTopToolbarSceneLayer extends JniTypeToken {}

    /**
     * Typed, non-owning alias of the native object. The native object is owned by {@link
     * SceneLayer} and freed in {@link SceneLayer#destroy()}; this handle must be released first.
     */
    private @Nullable JniRawPtr<NativeTopToolbarSceneLayer> mNativePtr;

    /** A means of accessing a {@link ResourceManager} for textures. */
    private final Supplier<? extends @Nullable ResourceManager> mResourceManagerSupplier;

    private final boolean mSkipUpdateOnProgress;

    private boolean mToolbarLayerDirty = true;
    private boolean mProgressBarDirty = true;

    /** Marks the corresponding layer dirty when a property in the model changes. */
    static void onPropertyChanged(PropertyModel model, TopToolbarSceneLayer view, PropertyKey key) {
        if (key == TopToolbarOverlayProperties.PROGRESS_BAR_INFO) {
            view.mProgressBarDirty = true;
        } else {
            view.mToolbarLayerDirty = true;
        }
    }

    /** A simple view binder that pushes dirty model properties to the view updater. */
    public static void bind(
            PropertyModel model, TopToolbarSceneLayer view, @Nullable PropertyKey key) {
        assert key == null;
        view.pushProperties(model);
    }

    /**
     * @param resourceManagerSupplier Access to a {@link ResourceManager} for textures.
     * @param skipUpdateOnProgress Whether unchanged layer updates should be skipped.
     */
    TopToolbarSceneLayer(
            Supplier<? extends @Nullable ResourceManager> resourceManagerSupplier,
            boolean skipUpdateOnProgress) {
        mResourceManagerSupplier = resourceManagerSupplier;
        mSkipUpdateOnProgress = skipUpdateOnProgress;
    }

    /** Push dirty information about the texture or progress bar to native. */
    private void pushProperties(PropertyModel model) {
        ResourceManager resourceManager = mResourceManagerSupplier.get();
        if (resourceManager == null) return;
        Rect toolbarRect = model.get(TopToolbarOverlayProperties.TOOLBAR_RECT);
        if (toolbarRect == null) toolbarRect = EMPTY_RECT;
        Rect locationBarRect = model.get(TopToolbarOverlayProperties.LOCATION_BAR_RECT);
        if (locationBarRect == null) locationBarRect = EMPTY_RECT;

        if (!mSkipUpdateOnProgress || mToolbarLayerDirty) {
            mToolbarLayerDirty = false;
            TopToolbarSceneLayerJni.get()
                    .updateToolbarLayer(
                            assumeNonNull(mNativePtr),
                            resourceManager,
                            model.get(TopToolbarOverlayProperties.RESOURCE_ID),
                            model.get(TopToolbarOverlayProperties.TOOLBAR_BACKGROUND_COLOR),
                            model.get(TopToolbarOverlayProperties.URL_BAR_RESOURCE_ID),
                            model.get(TopToolbarOverlayProperties.URL_BAR_COLOR),
                            model.get(TopToolbarOverlayProperties.X_OFFSET),
                            model.get(TopToolbarOverlayProperties.Y_OFFSET),
                            model.get(TopToolbarOverlayProperties.LEGACY_CONTENT_OFFSET),
                            model.get(TopToolbarOverlayProperties.SHOW_SHADOW),
                            model.get(TopToolbarOverlayProperties.VISIBLE),
                            model.get(TopToolbarOverlayProperties.ANONYMIZE),
                            model.get(TopToolbarOverlayProperties.DRAW_WITHOUT_CAPTURE),
                            toolbarRect.left,
                            toolbarRect.top,
                            toolbarRect.right,
                            toolbarRect.bottom,
                            locationBarRect.left,
                            locationBarRect.top,
                            locationBarRect.right,
                            locationBarRect.bottom,
                            model.get(TopToolbarOverlayProperties.TOOLBAR_OFFSET_TAG));
        }

        if (!mSkipUpdateOnProgress || mProgressBarDirty) {
            mProgressBarDirty = false;
            DrawingInfo progressInfo = model.get(TopToolbarOverlayProperties.PROGRESS_BAR_INFO);
            if (progressInfo == null) return;

            TopToolbarSceneLayerJni.get()
                    .updateProgressBar(
                            assumeNonNull(mNativePtr),
                            progressInfo.progressBarRect.left,
                            progressInfo.progressBarRect.top,
                            progressInfo.progressBarRect.width(),
                            progressInfo.progressBarRect.height(),
                            progressInfo.progressBarColor,
                            progressInfo.progressBarBackgroundRect.left,
                            progressInfo.progressBarBackgroundRect.top,
                            progressInfo.progressBarBackgroundRect.width(),
                            progressInfo.progressBarBackgroundRect.height(),
                            progressInfo.progressBarBackgroundColor,
                            progressInfo.progressBarStaticBackgroundRect.left,
                            progressInfo.progressBarStaticBackgroundRect.width(),
                            progressInfo.progressBarStaticBackgroundColor,
                            progressInfo.cornerRadius,
                            progressInfo.progressBarVisualUpdateAvailable,
                            progressInfo.visible);
        }
    }

    @Override
    public void setContentTree(SceneLayer contentTree) {
        TopToolbarSceneLayerJni.get().setContentTree(assumeNonNull(mNativePtr), contentTree);
    }

    @Override
    protected void initializeNative() {
        if (mNativePtr == null) {
            mNativePtr = TopToolbarSceneLayerJni.get().init(this);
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
    public interface Natives {
        JniRawPtr<NativeTopToolbarSceneLayer> init(TopToolbarSceneLayer self);

        void setContentTree(
                JniPtr<NativeTopToolbarSceneLayer> self,
                @JniType("android::SceneLayer*") SceneLayer contentTree);

        void updateToolbarLayer(
                JniPtr<NativeTopToolbarSceneLayer> self,
                ResourceManager resourceManager,
                int resourceId,
                int toolbarBackgroundColor,
                int urlBarResourceId,
                int urlBarColor,
                float xOffset,
                float yOffset,
                float legacyContentOffset,
                boolean showShadow,
                boolean visible,
                boolean anonymize,
                boolean drawWithoutCapture,
                int toolbarLeft,
                int toolbarTop,
                int toolbarRight,
                int toolbarBottom,
                int locationBarLeft,
                int locationBarTop,
                int locationBarRight,
                int locationBarBottom,
                @Nullable OffsetTag offsetTag);

        void updateProgressBar(
                JniPtr<NativeTopToolbarSceneLayer> self,
                int progressBarX,
                int progressBarY,
                int progressBarWidth,
                int progressBarHeight,
                int progressBarColor,
                int progressBarBackgroundX,
                int progressBarBackgroundY,
                int progressBarBackgroundWidth,
                int progressBarBackgroundHeight,
                int progressBarBackgroundColor,
                int progressBarStaticBackgroundX,
                int progressBarStaticBackgroundWidth,
                int progressBarStaticBackgroundColor,
                float cornerRadius,
                boolean progressBarVisualUpdateAvailable,
                boolean visible);
    }
}
