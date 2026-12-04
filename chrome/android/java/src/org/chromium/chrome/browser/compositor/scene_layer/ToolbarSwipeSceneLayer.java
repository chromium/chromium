// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.scene_layer;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.compositor.layouts.components.LayoutTab;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayer;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_ui.TabContentManager;

/** A SceneLayer that displays one or two tab content layers for toolbar swipe functionality. */
@NullMarked
@JNINamespace("android")
public class ToolbarSwipeSceneLayer extends SceneLayer {
    @JniType("::android::ToolbarSwipeSceneLayer")
    interface NativeToolbarSwipeSceneLayer extends JniTypeToken {}

    private final Context mContext;

    /**
     * Typed, non-owning alias of the native object. The native object is owned by {@link
     * SceneLayer} and freed in {@link SceneLayer#destroy()}; this handle must be released first.
     */
    private @Nullable JniRawPtr<NativeToolbarSwipeSceneLayer> mNativePtr;

    public ToolbarSwipeSceneLayer(Context context, TabContentManager tabContentManager) {
        mContext = context;
        ToolbarSwipeSceneLayerJni.get()
                .setTabContentManager(assumeNonNull(mNativePtr), tabContentManager);
    }

    public void update(@Nullable LayoutTab tab, boolean isLeftTab, int backgroundColor) {
        final float dpToPx = mContext.getResources().getDisplayMetrics().density;

        ToolbarSwipeSceneLayerJni.get()
                .updateLayer(
                        assumeNonNull(mNativePtr),
                        tab != null ? tab.get(LayoutTab.TAB_ID) : Tab.INVALID_TAB_ID,
                        isLeftTab,
                        tab != null ? tab.get(LayoutTab.CAN_USE_LIVE_TEXTURE) : false,
                        backgroundColor,
                        tab != null ? tab.get(LayoutTab.X) * dpToPx : 0,
                        tab != null ? tab.get(LayoutTab.Y) * dpToPx : 0);
    }

    @Override
    protected void initializeNative() {
        if (mNativePtr == null) {
            mNativePtr = ToolbarSwipeSceneLayerJni.get().init(this);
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
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public interface Natives {
        JniRawPtr<NativeToolbarSwipeSceneLayer> init(ToolbarSwipeSceneLayer self);

        void setTabContentManager(
                JniPtr<NativeToolbarSwipeSceneLayer> self,
                @JniType("android::TabContentManager*") TabContentManager tabContentManager);

        void updateLayer(
                JniPtr<NativeToolbarSwipeSceneLayer> self,
                int id,
                boolean leftTab,
                boolean canUseLiveLayer,
                int defaultBackgroundColor,
                float x,
                float y);
    }
}
