// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.scene_layer;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.OffsetTag;
import org.chromium.chrome.browser.compositor.layouts.components.LayoutTab;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayer;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;

/** A SceneLayer to render a static tab. */
@NullMarked
@JNINamespace("android")
public class StaticTabSceneLayer extends SceneLayer {
    @JniType("::android::StaticTabSceneLayer")
    interface NativeStaticTabSceneLayer extends JniTypeToken {}

    /**
     * ViewBinder for the StaticTabSceneLayer.
     *
     * @param model The model to bind.
     * @param view The View that the model bind to.
     * @param propertyKey The property of the view that changed. This is NULL until SceneLayer is
     *     able to do partial update.
     */
    public static void bind(
            PropertyModel model, StaticTabSceneLayer view, @Nullable PropertyKey propertyKey) {
        view.update(model);
    }

    /**
     * Typed, non-owning alias of the native object. The native object is owned by {@link
     * SceneLayer} and freed in {@link SceneLayer#destroy()}; this handle must be released first.
     */
    private final JniRawPtr<NativeStaticTabSceneLayer> mNativePtr;

    /**
     * Creates a {@link StaticTabSceneLayer}.
     *
     * @param canUseThumbnail Whether to allow drawing a cached static thumbnail when a live layer
     *     is expected ({@link LayoutTab#CAN_USE_LIVE_TEXTURE} is true) but not drawing. When {@link
     *     LayoutTab#CAN_USE_LIVE_TEXTURE} is false (e.g., native or sad pages), cached static
     *     thumbnails are still used as fallback.
     */
    public StaticTabSceneLayer(boolean canUseThumbnail) {
        mNativePtr = StaticTabSceneLayerJni.get().init(this, canUseThumbnail);
        assert mNativePtr != null;
    }

    /**
     * Update {@link StaticTabSceneLayer} with the given {@link PropertyModel}.
     *
     * @param model The {@link PropertyModel} to use.
     */
    public void update(PropertyModel model) {
        float x =
                model.get(LayoutTab.CONTENT_OFFSET_X)
                        + model.get(LayoutTab.RENDER_X) * LayoutTab.sDpToPx;
        float y =
                model.get(LayoutTab.CONTENT_OFFSET_Y)
                        + model.get(LayoutTab.RENDER_Y) * LayoutTab.sDpToPx;

        // Check isActiveLayout to prevent pushing a TAB_ID for a static layer that may already be
        // invalidated by the next layout.
        StaticTabSceneLayerJni.get()
                .updateTabLayer(
                        mNativePtr,
                        model.get(LayoutTab.IS_ACTIVE_LAYOUT)
                                ? model.get(LayoutTab.TAB_ID)
                                : Tab.INVALID_TAB_ID,
                        model.get(LayoutTab.CAN_USE_LIVE_TEXTURE),
                        model.get(LayoutTab.BACKGROUND_COLOR),
                        x,
                        y,
                        model.get(LayoutTab.CONTENT_OFFSET_TAG));
    }

    /**
     * Set {@link TabContentManager}.
     *
     * @param tabContentManager {@link TabContentManager} to set.
     */
    public void setTabContentManager(TabContentManager tabContentManager) {
        StaticTabSceneLayerJni.get().setTabContentManager(mNativePtr, tabContentManager);
    }

    @Override
    protected void initializeNative() {
        // Native side is initialized in the constructor to pass canUseThumbnail.
    }

    @Override
    public void destroy() {
        mNativePtr.release();
        super.destroy();
    }

    @NativeMethods
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public interface Natives {
        JniRawPtr<NativeStaticTabSceneLayer> init(
                StaticTabSceneLayer self, boolean canUseThumbnail);

        void updateTabLayer(
                JniPtr<NativeStaticTabSceneLayer> self,
                int id,
                boolean canUseLiveLayer,
                int backgroundColor,
                float x,
                float y,
                @JniType("viz::OffsetTag") @Nullable OffsetTag contentLayerOffsetToken);

        void setTabContentManager(
                JniPtr<NativeStaticTabSceneLayer> self,
                @JniType("android::TabContentManager*") TabContentManager tabContentManager);
    }
}
