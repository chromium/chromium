// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.scene_layer;

import androidx.annotation.ColorInt;
import androidx.annotation.Px;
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
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayer;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.List;

/**
 * A SceneLayer to render a static tab. The scene to render is described by the properties in {@link
 * StaticTabSceneProperties}.
 */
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
     * @param canUseThumbnail Whether to fall back to a cached thumbnail when a tab's live layer is
     *     missing or not drawing content. Applies only when {@link
     *     StaticTabContent#canUseLiveTexture} is {@code true}. Otherwise (for example, for native
     *     or sad pages), this layer always uses a cached thumbnail if available.
     */
    public StaticTabSceneLayer(boolean canUseThumbnail) {
        mNativePtr = StaticTabSceneLayerJni.get().init(this, canUseThumbnail);
        assert mNativePtr != null;
    }

    /**
     * Update {@link StaticTabSceneLayer} with the given {@link PropertyModel}.
     *
     * @param model The {@link PropertyModel} to use. Must contain all keys in {@link
     *     StaticTabSceneProperties#ALL_KEYS}, with a non-null {@link
     *     StaticTabSceneProperties#PANES} value.
     */
    public void update(PropertyModel model) {
        update(
                model.get(StaticTabSceneProperties.IS_ACTIVE_LAYOUT),
                model.get(StaticTabSceneProperties.CONTENT_OFFSET_X),
                model.get(StaticTabSceneProperties.CONTENT_OFFSET_Y),
                model.get(StaticTabSceneProperties.BACKGROUND_COLOR),
                model.get(StaticTabSceneProperties.CONTENT_OFFSET_TAG),
                model.get(StaticTabSceneProperties.PANES));
    }

    /**
     * Update {@link StaticTabSceneLayer} with the given scene.
     *
     * @param isActiveLayout See {@link StaticTabSceneProperties#IS_ACTIVE_LAYOUT}.
     * @param contentOffsetX See {@link StaticTabSceneProperties#CONTENT_OFFSET_X}.
     * @param contentOffsetY See {@link StaticTabSceneProperties#CONTENT_OFFSET_Y}.
     * @param backgroundColor See {@link StaticTabSceneProperties#BACKGROUND_COLOR}.
     * @param contentOffsetTag See {@link StaticTabSceneProperties#CONTENT_OFFSET_TAG}.
     * @param panes See {@link StaticTabSceneProperties#PANES}.
     */
    public void update(
            boolean isActiveLayout,
            @Px float contentOffsetX,
            @Px float contentOffsetY,
            @ColorInt int backgroundColor,
            @Nullable OffsetTag contentOffsetTag,
            List<StaticTabPane> panes) {
        // TODO(crbug.com/590251591): Draw every pane, and clip a pane with bounds. The native
        // StaticTabSceneLayer draws one tab without bounds, so only the position and the content
        // of the first pane are passed on.
        assert panes.size() <= 1 : "The native StaticTabSceneLayer draws at most one pane.";

        int tabId = Tab.INVALID_TAB_ID;
        boolean canUseLiveTexture = false;
        float x = contentOffsetX;
        float y = contentOffsetY;
        if (!panes.isEmpty()) {
            StaticTabPane pane = panes.get(0);
            // Check isActiveLayout to prevent pushing a tab id for a static layer that may already
            // be invalidated by the next layout.
            if (isActiveLayout) tabId = pane.content.tabId;
            canUseLiveTexture = pane.content.canUseLiveTexture;
            x += pane.x;
            y += pane.y;
        }

        StaticTabSceneLayerJni.get()
                .updateTabLayer(
                        mNativePtr,
                        tabId,
                        canUseLiveTexture,
                        backgroundColor,
                        x,
                        y,
                        contentOffsetTag);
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
